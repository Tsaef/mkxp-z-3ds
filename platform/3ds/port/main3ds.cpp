// mkxp-z-3ds — point d'entrée du vrai mkxp-z sur 3DS (remplace src/main.cpp).
// Pas de fenêtre ni de thread d'événements : le jeu (thread RGSS) tourne sur le thread
// principal, et EventThread::notifyFrame lit les touches à chaque Graphics.update.

#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <SDL_image.h>
#include <SDL_ttf.h>

#include "binding.h"
#include "config.h"
#include "eventthread.h"
#include "exception.h"
#include "gl-fun.h"
#include "sharedstate.h"

#include <ruby.h>

#include <exception>
#include <stdexcept>

#define BASE_DIR "/3ds/mkxp-z-3ds"
#define GAME_DIR BASE_DIR "/game"
#define LOG_PATH BASE_DIR "/log.txt"

// La pile par défaut d'une appli 3DS (32 Ko) est bien trop petite pour Ruby.
extern "C" {
u32 __stacksize__ = 1024 * 1024;
}

RGSSThreadData *mkxp3ds_rtData = nullptr;

// Étapes du démarrage, écrites dans log.txt au fur et à mesure (fichier non bufferisé).
static void step(const char *what)
{
	fprintf(stderr, "[etape] %s\n", what);
}

// Plantage CPU (accès mémoire invalide, instruction illégale...) : sans ça, Luma
// affiche son écran de crash et on ne sait pas où. On affiche les registres utiles
// et on les écrit dans log.txt ; l'adresse PC se retrouve ensuite dans le .elf.
static u8 exc_stack[0x8000] __attribute__((aligned(8)));
static void on_cpu_exception(ERRF_ExceptionInfo *excep, CpuRegisters *regs)
{
	static const char *types[] = { "prefetch abort", "data abort", "undefined instruction", "VFP" };
	const char *t = excep->type < 4 ? types[excep->type] : "?";
	char msg[256];
	snprintf(msg, sizeof msg,
	         "CRASH CPU : %s\npc=%08lx lr=%08lx sp=%08lx\nadresse fautive=%08lx fsr=%08lx\n",
	         t, (unsigned long)regs->pc, (unsigned long)regs->lr, (unsigned long)regs->sp,
	         (unsigned long)excep->far, (unsigned long)excep->fsr);
	printf("\n\x1b[31m%s\x1b[0mEnvoie log.txt. Eteins la console (POWER).\n", msg);
	fputs(msg, stderr);
	// Pile d'appel brute : quelques mots de la pile qui ressemblent à des adresses de code.
	u32 *sp = (u32 *)regs->sp;
	fputs("pile:", stderr);
	for (int i = 0, n = 0; i < 1024 && n < 24; i++) {
		u32 v = sp[i];
		if (v >= 0x00100000 && v < 0x01000000) {
			fprintf(stderr, " %08lx", (unsigned long)v);
			n++;
		}
	}
	fputs("\n", stderr);
	fflush(stderr);
	for (;;)
		svcSleepThread(1000000000LL);
}

static void wait_start(void)
{
	printf("\nSTART pour quitter.\n");
	while (aptMainLoop()) {
		hidScanInput();
		if (hidKeysDown() & KEY_START)
			break;
		gspWaitForVBlank();
	}
}

// rb_bug() et les assertions finissent dans abort() : on garde l'écran lisible.
extern "C" void __real_abort(void);
extern "C" void __wrap_abort(void)
{
	fflush(stderr);
	printf("\n\x1b[31mPlantage.\x1b[0m Rapport : sd:" LOG_PATH "\n");
	if (FILE *log = fopen(LOG_PATH, "r")) {
		char line[128];
		for (int i = 0; i < 8 && fgets(line, sizeof line, log); i++)
			printf("%s", line);
		fclose(log);
	}
	wait_start();
	gfxExit();
	exit(1);
}

// Extensions Ruby liées en statique. Remplace l'Init_ext vide de libruby-static
// (dmyext.o) : appelé par ruby_options(), avant le chargement des scripts.
extern "C" void Init_zlib(void);
extern "C" void Init_ext(void)
{
	Init_zlib();
	rb_provide("zlib");
	rb_provide("zlib.so");
}

// Exception C++ jamais attrapée : std::terminate() -> abort() sans message.
// On affiche son type et son texte avant de laisser __wrap_abort prendre le relais.
static void on_terminate()
{
	const char *msg = "exception inconnue";
	std::string buf;
	if (std::exception_ptr e = std::current_exception()) {
		try {
			std::rethrow_exception(e);
		} catch (const Exception &exc) {
			buf = "mkxp Exception : " + exc.msg;
		} catch (const std::exception &exc) {
			buf = std::string("std::exception : ") + exc.what();
		} catch (...) {
		}
		if (!buf.empty())
			msg = buf.c_str();
	}
	fprintf(stderr, "Exception C++ non attrapee : %s\n", msg);
	printf("\x1b[31mException C++ :\x1b[0m\n%s\n", msg);
	abort();
}

static bool fail(const char *what, const char *detail)
{
	printf("\x1b[31m%s\x1b[0m\n%s\n", what, detail ? detail : "");
	fprintf(stderr, "%s: %s\n", what, detail ? detail : "");
	return false;
}

static bool run(int argc, char **argv)
{
	step("SDL_Init");
	SDL_SetMainReady();
	if (SDL_Init(SDL_INIT_TIMER | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) < 0)
		return fail("SDL_Init", SDL_GetError());

	if (chdir(GAME_DIR) != 0)
		return fail("Pas de jeu dans sd:" GAME_DIR, "Copie un jeu RPG Maker XP/VX/Ace complet.");

	step("Config::read (mkxp.json, Game.ini)");
	Config conf;
	conf.read(argc, argv);
	printf("Jeu : %s (RGSS%d)\n", conf.game.title.c_str(), conf.rgssVersion);

	step("IMG_Init / TTF_Init");
	int imgFlags = IMG_INIT_PNG | IMG_INIT_JPG;
	if ((IMG_Init(imgFlags) & imgFlags) != imgFlags)
		return fail("IMG_Init", SDL_GetError());
	if (TTF_Init() < 0)
		return fail("TTF_Init", SDL_GetError());

	step("initGLFunctions");
	try {
		initGLFunctions();
	} catch (const Exception &exc) {
		return fail("GL", exc.msg.c_str());
	}

	EventThread ethread;
	RGSSThreadData rtData(&ethread, argv[0], nullptr, nullptr, 60, 1, conf, nullptr);
	mkxp3ds_rtData = &rtData;

	printf("Initialisation de mkxp-z...\n");
	step("SharedState::initInstance");
	try {
		SharedState::initInstance(&rtData);
	} catch (const Exception &exc) {
		return fail("SharedState", exc.msg.c_str());
	}

	printf("Lancement des scripts du jeu...\n");
	step("scriptBinding->execute");
	scriptBinding->execute();

	if (!rtData.rgssErrorMsg.empty())
		fail("Erreur du jeu :", rtData.rgssErrorMsg.c_str());
	else
		printf("\x1b[32mFin du jeu.\x1b[0m\n");

	SharedState::finiInstance();
	return true;
}

int main(int argc, char **argv)
{
	gfxInitDefault();
	consoleInit(GFX_BOTTOM, NULL);

	bool isNew3DS = false;
	APT_CheckNew3DS(&isNew3DS);
	if (isNew3DS)
		osSetSpeedupEnable(true);

	printf("mkxp-z-3ds [%s] (%s)\n\n", BUILD_ID, isNew3DS ? "New 3DS" : "Old 3DS");

	mkdir(BASE_DIR, 0777);
	if (freopen(LOG_PATH, "w", stderr))
		setvbuf(stderr, NULL, _IONBF, 0);
	fprintf(stderr, "mkxp-z-3ds %s\n", BUILD_ID);
	std::set_terminate(on_terminate);
	threadOnException(on_cpu_exception, exc_stack + sizeof(exc_stack), WRITE_DATA_TO_HANDLER_STACK);

	static char arg0[] = "sdmc:" GAME_DIR "/Game.exe";
	char *args[] = { arg0, nullptr };
	(void)argc;
	(void)argv;
	run(1, args);

	wait_start();
	SDL_Quit();
	gfxExit();
	return 0;
}
