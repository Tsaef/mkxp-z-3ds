// mkxp-z-3ds — jalon 2 : SDL2 + lecture d'un vrai jeu RPG Maker sur la SD.
// Initialise SDL (timers, manette, audio), démarre Ruby avec zlib, puis charge
// et décompresse Data/Scripts.rxdata du jeu placé dans sdmc:/3ds/mkxp-z-3ds/game/.

#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>

#define SDL_MAIN_HANDLED
#include <SDL.h>

#include <ruby.h>

#ifndef BUILD_ID
#define BUILD_ID "local"
#endif

// La pile par défaut d'une appli 3DS (32 Ko) est bien trop petite pour Ruby.
u32 __stacksize__ = 1024 * 1024;

// Extensions Ruby liées en statique (voir scripts/build-ruby.sh).
void Init_zlib(void);

#define GAME_DIR "/3ds/mkxp-z-3ds/game"
#define LOG_PATH "/3ds/mkxp-z-3ds/log.txt"

// Un plantage interne de Ruby (rb_bug) affiche un rapport très long puis appelle
// abort(), qui ramène au Homebrew Launcher. On envoie stderr dans un fichier et
// on intercepte abort() (-Wl,--wrap=abort) pour laisser le temps de lire l'écran.
void __real_abort(void);
void __wrap_abort(void)
{
	fflush(stderr);
	printf("\n\x1b[31mPlantage de Ruby.\x1b[0m Rapport dans\nsd:" LOG_PATH "\n");
	FILE *log = fopen(LOG_PATH, "r");
	if (log) {
		// Les premières lignes du rapport contiennent la cause.
		char line[128];
		for (int i = 0; i < 6 && fgets(line, sizeof line, log); i++)
			printf("%s", line);
		fclose(log);
	}
	printf("\nSTART pour quitter.\n");
	while (aptMainLoop()) {
		hidScanInput();
		if (hidKeysDown() & KEY_START)
			break;
		gspWaitForVBlank();
	}
	gfxExit();
	exit(1);
}

static const char *game_script =
	"$stdout.sync = true\n"
	"def mkxp_jalon2\n"
	"dir = '" GAME_DIR "'\n"
	"puts \"Ruby #{RUBY_VERSION}, zlib #{Zlib::ZLIB_VERSION}\"\n"
	"unless File.directory?(dir)\n"
	"  puts \"\\e[33mPas de jeu : copie un jeu RPG Maker XP\\e[0m\"\n"
	"  puts \"\\e[33mdans sd:#{dir}/\\e[0m\"\n"
	"  return\n"
	"end\n"
	"ini = File.join(dir, 'Game.ini')\n"
	"if File.exist?(ini)\n"
	"  title = File.read(ini, mode: 'rb')[/^Title=(.*)$/, 1].to_s.strip\n"
	"  puts \"Jeu : #{title.force_encoding('UTF-8').scrub}\"\n"
	"end\n"
	"%w[Game.rgssad Game.rgss2a Game.rgss3a].each do |a|\n"
	"  puts \"\\e[33mArchive chiffree #{a} : pas encore geree\\e[0m\" if File.exist?(File.join(dir, a))\n"
	"end\n"
	"path = File.join(dir, 'Data', 'Scripts.rxdata')\n"
	"unless File.exist?(path)\n"
	"  puts \"\\e[31mIntrouvable : Data/Scripts.rxdata\\e[0m\"\n"
	"  return\n"
	"end\n"
	"t0 = Time.now\n"
	"scripts = File.open(path, 'rb') { |f| Marshal.load(f) }\n"
	"t1 = Time.now\n"
	"puts \"#{scripts.size} scripts charges en #{((t1 - t0) * 1000).round} ms\"\n"
	"total = 0\n"
	"lines = 0\n"
	"codes = scripts.map do |s|\n"
	"  code = Zlib::Inflate.inflate(s[2]).force_encoding('UTF-8')\n"
	"  total += code.bytesize\n"
	"  lines += code.count(\"\\n\")\n"
	"  code\n"
	"end\n"
	"t2 = Time.now\n"
	"puts \"Decompresses : #{total / 1024} Ko, #{lines} lignes\"\n"
	"puts \"en #{((t2 - t1) * 1000).round} ms\"\n"
	"names = scripts.map { |s| s[1].to_s.force_encoding('UTF-8').scrub }.reject(&:empty?)\n"
	"puts \"Premiers : #{names.first(4).join(', ')}\"\n"
	"puts \"Dernier  : #{names.last}\"\n"
	"ok = 0\n"
	"bad = nil\n"
	"codes.each_with_index do |code, i|\n"
	"  begin\n"
	"    RubyVM::InstructionSequence.compile(code)\n"
	"    ok += 1\n"
	"  rescue SyntaxError\n"
	"    bad ||= scripts[i][1]\n"
	"  end\n"
	"end\n"
	"puts \"Compiles : #{ok}/#{scripts.size} en #{((Time.now - t2) * 1000).round} ms\"\n"
	"puts \"Echec sur : #{bad}\" if bad\n"
	"end\n"
	"mkxp_jalon2\n";

static void print_ruby_error(void)
{
	VALUE err = rb_errinfo();
	rb_set_errinfo(Qnil);
	VALUE msg = rb_funcall(err, rb_intern("full_message"), 0);
	printf("\x1b[31mErreur Ruby :\x1b[0m\n%s\n", StringValueCStr(msg));
}

static VALUE init_exts(VALUE unused)
{
	(void)unused;
	Init_zlib();
	rb_provide("zlib");
	rb_provide("zlib.so");
	return Qnil;
}

static void run_ruby(void)
{
	int argc = 1;
	char *argv_store[] = { (char *)"mkxp-z-3ds", NULL };
	char **argv = argv_store;

	ruby_sysinit(&argc, &argv);
	{
		RUBY_INIT_STACK;
		ruby_init();

		// Comme mkxp-z : ruby_options("-e ''") charge les méthodes écrites en Ruby
		// (Marshal.load, Array#pack...) et le prélude.
		char *opts[] = { (char *)"mkxp-z-3ds", (char *)"-e", (char *)"", NULL };
		ruby_options(3, opts);

		int state = 0;
		rb_protect(init_exts, Qnil, &state);
		if (state) {
			print_ruby_error();
			return;
		}

		rb_eval_string_protect(game_script, &state);
		if (state)
			print_ruby_error();
		else
			printf("\x1b[32mJalon 2 : OK\x1b[0m\n");
		fflush(stdout);
	}
}

static void init_sdl(void)
{
	SDL_SetMainReady();

	if (SDL_Init(SDL_INIT_TIMER | SDL_INIT_JOYSTICK | SDL_INIT_EVENTS) != 0) {
		printf("\x1b[31mSDL_Init : %s\x1b[0m\n", SDL_GetError());
		return;
	}
	SDL_version v;
	SDL_GetVersion(&v);
	printf("SDL %d.%d.%d, %d manette(s)\n", v.major, v.minor, v.patch, SDL_NumJoysticks());
	if (SDL_NumJoysticks() > 0)
		SDL_JoystickOpen(0);

	// L'audio a besoin du firmware DSP (sd:/3ds/dspfirm.cdc, dumpé avec DSP1).
	if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
		printf("\x1b[33mAudio : %s\x1b[0m\n", SDL_GetError());
	else
		printf("Audio : %s\n", SDL_GetCurrentAudioDriver());
}

int main(void)
{
	gfxInitDefault();
	consoleInit(GFX_TOP, NULL);

	bool isNew3DS = false;
	APT_CheckNew3DS(&isNew3DS);
	if (isNew3DS)
		osSetSpeedupEnable(true); // 804 MHz + cache L2 sur New 3DS

	printf("mkxp-z-3ds - jalon 2c [%s] (%s)\n\n", BUILD_ID, isNew3DS ? "New 3DS" : "Old 3DS");

	mkdir("/3ds/mkxp-z-3ds", 0777);
	if (freopen(LOG_PATH, "w", stderr))
		setvbuf(stderr, NULL, _IONBF, 0);
	init_sdl();
	run_ruby();
	printf("\nBoutons : test SDL. START pour quitter.\n");

	unsigned frame = 0;
	while (aptMainLoop()) {
		// Compteur en bas de l'écran : s'il n'avance pas, la boucle est figée.
		if (++frame % 30 == 0) {
			printf("\x1b[s\x1b[30;1Hboucle : %u s   \x1b[u", frame / 60);
			fflush(stdout);
		}
		// Sur 3DS, c'est le pilote vidéo de SDL qui appelle hidScanInput().
		// Tant que la vidéo SDL n'est pas initialisée (jalon 3), on le fait nous-mêmes,
		// avant SDL_PollEvent pour que la manette SDL voie les appuis.
		hidScanInput();
		SDL_Event ev;
		while (SDL_PollEvent(&ev)) {
			if (ev.type == SDL_JOYBUTTONDOWN)
				printf("bouton %d ", ev.jbutton.button);
		}
		if (hidKeysDown() & KEY_START)
			break;
		gfxFlushBuffers();
		gfxSwapBuffers();
		gspWaitForVBlank();
	}

	SDL_Quit();
	gfxExit();
	return 0;
}
