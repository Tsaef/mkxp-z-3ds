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

#define BASE_DIR "/3ds/mkxp-z-3ds"
#define GAME_DIR BASE_DIR "/game"
#define LOG_PATH BASE_DIR "/log.txt"

// La pile par défaut d'une appli 3DS (32 Ko) est bien trop petite pour Ruby.
extern "C" {
u32 __stacksize__ = 1024 * 1024;
}

RGSSThreadData *mkxp3ds_rtData = nullptr;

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

static bool fail(const char *what, const char *detail)
{
	printf("\x1b[31m%s\x1b[0m\n%s\n", what, detail ? detail : "");
	fprintf(stderr, "%s: %s\n", what, detail ? detail : "");
	return false;
}

static bool run(int argc, char **argv)
{
	SDL_SetMainReady();
	if (SDL_Init(SDL_INIT_TIMER | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) < 0)
		return fail("SDL_Init", SDL_GetError());

	if (chdir(GAME_DIR) != 0)
		return fail("Pas de jeu dans sd:" GAME_DIR, "Copie un jeu RPG Maker XP/VX/Ace complet.");

	Config conf;
	conf.read(argc, argv);
	printf("Jeu : %s (RGSS%d)\n", conf.game.title.c_str(), conf.rgssVersion);

	int imgFlags = IMG_INIT_PNG | IMG_INIT_JPG;
	if ((IMG_Init(imgFlags) & imgFlags) != imgFlags)
		return fail("IMG_Init", SDL_GetError());
	if (TTF_Init() < 0)
		return fail("TTF_Init", SDL_GetError());

	try {
		initGLFunctions();
	} catch (const Exception &exc) {
		return fail("GL", exc.msg.c_str());
	}

	EventThread ethread;
	RGSSThreadData rtData(&ethread, argv[0], nullptr, nullptr, 60, 1, conf, nullptr);
	mkxp3ds_rtData = &rtData;

	printf("Initialisation de mkxp-z...\n");
	try {
		SharedState::initInstance(&rtData);
	} catch (const Exception &exc) {
		return fail("SharedState", exc.msg.c_str());
	}

	printf("Lancement des scripts du jeu...\n");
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
