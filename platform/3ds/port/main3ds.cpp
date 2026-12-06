// mkxp-z-3ds — point d'entrée du vrai mkxp-z sur 3DS (remplace src/main.cpp).
// Pas de fenêtre ni de thread d'événements : le jeu (thread RGSS) tourne sur le thread
// principal, et EventThread::notifyFrame lit les touches à chaque Graphics.update.

#include <3ds.h>
#include <3ds/allocator/mappable.h>
#include <3ds/3dslink.h>
#include <netinet/in.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include <poll.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <string.h>
#include <string>

#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <SDL_image.h>
#include <SDL_ttf.h>

#include "binding.h"
#include "config.h"
#include "eventthread.h"
#include "input/keybindings.h"
#include "exception.h"
#include "gl-fun.h"
#include "sharedstate.h"

#include <ruby.h>

#include <exception>
#include <stdexcept>

#define BASE_DIR "/3ds/mkxp-z-3ds"
#define DEFAULT_GAME_DIR BASE_DIR "/game"
#define LOG_PATH BASE_DIR "/log.txt"

// Dossier du jeu : celui du .3dsx s'il contient un Game.ini (ex. sd:/3ds/Pokemon Z/),
// sinon sd:/3ds/mkxp-z-3ds/game/. Toujours sous forme "/3ds/...", sans "sdmc:".
static std::string game_dir = DEFAULT_GAME_DIR;

static std::string strip_device(const char *path)
{
	// "sdmc:/3ds/x" -> "/3ds/x" ; tout autre chemin est renvoyé tel quel.
	if (!strncmp(path, "sdmc:/", 6))
		return std::string(path + 5);
	return std::string(path);
}

extern "C" char *mkxp3ds_GetBasePath(void)
{
	return SDL_strdup((game_dir + "/").c_str());
}

// Sauvegardes et mkxp.json utilisateur : sd:/3ds/mkxp-z-3ds/saves/<nom du jeu>/
extern "C" char *mkxp3ds_GetPrefPath(const char *org, const char *app)
{
	(void)org;
	std::string name = (app && *app) ? app : "game";
	for (char &c : name)
		if (strchr("\\/:*?\"<>|", c))
			c = '_';
	std::string path = BASE_DIR "/saves";
	mkdir(path.c_str(), 0777);
	path += "/" + name;
	mkdir(path.c_str(), 0777);
	return SDL_strdup((path + "/").c_str());
}

// newlib renvoie "sdmc:/3ds/..." : ghc::filesystem le considère comme relatif et le
// recolle au dossier courant à l'infini. On retire le préfixe de périphérique
// (sdmc: est le périphérique par défaut, "/3ds/..." y mène aussi).
extern "C" char *__real_getcwd(char *buf, size_t size);
extern "C" char *__wrap_getcwd(char *buf, size_t size)
{
	char *r = __real_getcwd(buf, size);
	if (r && !strncmp(r, "sdmc:/", 6))
		memmove(r, r + 5, strlen(r + 5) + 1);
	return r;
}

// La pile par défaut d'une appli 3DS (32 Ko) est bien trop petite pour Ruby.
extern "C" {
u32 __stacksize__ = 1024 * 1024;
}

// Répartition de la mémoire de l'appli (remplace celle de libctru) :
// - tas (malloc) : tout ce qu'on peut, mais la zone d'adresses du tas ne fait que
//   96 Mo (0x08000000-0x0E000000) ; on garde au moins 24 Mo de linéaire ;
// - mémoire linéaire (textures, GPU) : le reste. Avec la version .cia (178 Mo sur
//   New 3DS) ça fait ~80 Mo, dans lesquels malloc déborde quand le tas est plein
//   (voir __wrap_malloc).
extern "C" {
extern char *fake_heap_start, *fake_heap_end;
extern u32 __ctru_heap, __ctru_linear_heap, __ctru_heap_size, __ctru_linear_heap_size;
void __system_allocateHeaps(void)
{
	Handle reslimit = 0;
	if (R_FAILED(svcGetResourceLimit(&reslimit, CUR_PROCESS_HANDLE)))
		svcBreak(USERBREAK_PANIC);
	s64 maxCommit = 0, currentCommit = 0;
	ResourceLimitType type = RESLIMIT_COMMIT;
	svcGetResourceLimitLimitValues(&maxCommit, reslimit, &type, 1);
	svcGetResourceLimitCurrentValues(&currentCommit, reslimit, &type, 1);
	svcCloseHandle(reslimit);
	u32 remaining = (u32)(maxCommit - currentCommit) & ~0xFFF;

	const u32 heap_max = OS_HEAP_AREA_END - OS_HEAP_AREA_BEGIN;
	const u32 linear_min = 24 << 20;
	u32 heap = remaining > linear_min ? remaining - linear_min : remaining / 2;
	if (heap > heap_max)
		heap = heap_max;
	heap &= ~0xFFF;
	__ctru_heap_size = heap;
	__ctru_linear_heap_size = remaining - heap;

	if (R_FAILED(svcControlMemory(&__ctru_heap, OS_HEAP_AREA_BEGIN, 0, __ctru_heap_size, MEMOP_ALLOC,
	                              (MemPerm)(MEMPERM_READ | MEMPERM_WRITE))))
		svcBreak(USERBREAK_PANIC);
	if (R_FAILED(svcControlMemory(&__ctru_linear_heap, 0, 0, __ctru_linear_heap_size, MEMOP_ALLOC_LINEAR,
	                              (MemPerm)(MEMPERM_READ | MEMPERM_WRITE))))
		svcBreak(USERBREAK_PANIC);
	mappableInit(OS_MAP_AREA_BEGIN, OS_MAP_AREA_END);
	fake_heap_start = (char *)__ctru_heap;
	fake_heap_end = fake_heap_start + __ctru_heap_size;
}
}

RGSSThreadData *mkxp3ds_rtData = nullptr;
#ifdef MKXPZ_LEGACY_RUBY
extern "C" {
void ruby_init_stack(VALUE *addr);
extern char *ruby_sourcefile;
extern int ruby_sourceline;
}
#endif

// Lancé via 3dslink (tools/3ds-test.py) : le journal part sur le réseau vers le PC.
static bool net_log = false;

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
#ifdef MKXPZ_LEGACY_RUBY
	// Dernière ligne Ruby exécutée (section de script du jeu).
	fprintf(stderr, "ruby: %s:%d\n", ruby_sourcefile ? ruby_sourcefile : "?", ruby_sourceline);
#endif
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
	printf("\n\x1b[31mPlantage.\x1b[0m Rapport : %s\n", net_log ? "envoye au PC" : "sd:" LOG_PATH);
	if (FILE *log = net_log ? nullptr : fopen(LOG_PATH, "r")) {
		char line[128];
		for (int i = 0; i < 8 && fgets(line, sizeof line, log); i++)
			printf("%s", line);
		fclose(log);
	}
	wait_start();
	gfxExit();
	exit(1);
}

// Win32API / MiniFFI pour la 3DS : écrit en Ruby (port/ruby/win32api_3ds.rb),
// embarqué dans le binaire et évalué avant les scripts du jeu.
#include "win32api_3ds.rb.xxd"

// Échecs d'allocation : taille demandée et ligne Ruby en cours (diagnostic de
// "[FATAL] failed to allocate memory").
extern "C" {
void *__real_malloc(size_t);
void *__real_realloc(void *, size_t);
void *__real_calloc(size_t, size_t);
static void alloc_failed(const char *fn, size_t n)
{
	static bool busy = false;
	if (busy)
		return;
	busy = true;
	struct mallinfo mi = mallinfo();
	char buf[256];
	int len = snprintf(buf, sizeof buf, "[memoire] %s(%lu octets) a echoue : utilise %lu Ko, libre %lu Ko (plus gros bloc libre inconnu)"
#ifdef MKXPZ_LEGACY_RUBY
	                   " ruby %s:%d"
#endif
	                   "\n", fn, (unsigned long)n, (unsigned long)(mi.uordblks >> 10), (unsigned long)(mi.fordblks >> 10)
#ifdef MKXPZ_LEGACY_RUBY
	                   , ruby_sourcefile ? ruby_sourcefile : "?", ruby_sourceline
#endif
	);
	fwrite(buf, 1, len, stderr);
	fflush(stderr);
	busy = false;
}
static void big_alloc(const char *fn, size_t n)
{
	static bool busy = false;
	if (busy)
		return;
	busy = true;
	struct mallinfo mi = mallinfo();
	char buf[200];
	int len = snprintf(buf, sizeof buf, "[gros bloc] %s(%lu Ko) tas %lu Mo"
#ifdef MKXPZ_LEGACY_RUBY
	                   " ruby %s:%d"
#endif
	                   "\n", fn, (unsigned long)(n >> 10), (unsigned long)(mi.uordblks >> 20)
#ifdef MKXPZ_LEGACY_RUBY
	                   , ruby_sourcefile ? ruby_sourcefile : "?", ruby_sourceline
#endif
	);
	fwrite(buf, 1, len, stderr);
	busy = false;
}
// Débordement : quand le tas (96 Mo max) est plein, malloc prend dans la mémoire
// linéaire libre. free/realloc reconnaissent ces blocs à leur adresse.
void __real_free(void *);
static inline bool in_linear(const void *p)
{
	return (u32)p >= __ctru_linear_heap && (u32)p < __ctru_linear_heap + __ctru_linear_heap_size;
}
static unsigned linear_overflow_kb = 0;
static void *overflow_alloc(size_t n)
{
	void *p = linearAlloc(n ? n : 1);
	if (p) {
		linear_overflow_kb += linearGetSize(p) >> 10;
		static unsigned warned = 0;
		if (linear_overflow_kb >= warned + 4096) {
			warned = linear_overflow_kb;
			fprintf(stderr, "[memoire] tas plein : %u Ko pris en memoire lineaire\n", linear_overflow_kb);
		}
	}
	return p;
}
void __wrap_free(void *p)
{
	if (!p)
		return;
	if (in_linear(p)) {
		linear_overflow_kb -= linearGetSize(p) >> 10;
		linearFree(p);
	} else {
		__real_free(p);
	}
}
void *__wrap_malloc(size_t n)
{
	void *p = __real_malloc(n);
	if (!p && n)
		p = overflow_alloc(n);
	if (!p && n)
		alloc_failed("malloc", n);
	else if (n >= 1024 * 1024)
		big_alloc("malloc", n);
	return p;
}
void *__wrap_realloc(void *o, size_t n)
{
	if (!o)
		return __wrap_malloc(n);
	if (!n) {
		__wrap_free(o);
		return nullptr;
	}
	if (in_linear(o)) {
		size_t old = linearGetSize(o);
		if (n <= old)
			return o;
		void *p = __wrap_malloc(n);
		if (p) {
			memcpy(p, o, old);
			__wrap_free(o);
		}
		return p;
	}
	void *p = __real_realloc(o, n);
	if (!p) {
		p = overflow_alloc(n);
		if (p) {
			size_t old = malloc_usable_size(o);
			memcpy(p, o, old < n ? old : n);
			__real_free(o);
		} else {
			alloc_failed("realloc", n);
		}
	} else if (n >= 1024 * 1024) {
		big_alloc("realloc", n);
	}
	return p;
}
void *__wrap_calloc(size_t a, size_t b)
{
	void *p = __real_calloc(a, b);
	if (!p && a && b) {
		p = overflow_alloc(a * b);
		if (p)
			memset(p, 0, a * b);
		else
			alloc_failed("calloc", a * b);
	}
	return p;
}
}

static VALUE mkxp3ds_heap_kb(VALUE)
{
	struct mallinfo mi = mallinfo();
	return INT2FIX((long)(mi.uordblks >> 10));
}

static void define_win32api(void)
{
	std::string code((const char *)mkxp3ds_win32api_rb, mkxp3ds_win32api_rb_len);
	int state = 0;
	rb_eval_string_protect(code.c_str(), &state);
	if (state)
		fprintf(stderr, "win32api_3ds.rb : erreur %d au chargement\n", state);
}

// Extensions Ruby liées en statique + Win32API factice. Appelé par binding-mri.cpp
// juste après l'initialisation de Ruby (patch __3DS__), avant les scripts du jeu.
extern "C" void Init_zlib(void);
extern "C" void mkxp3ds_ruby_post_init(void)
{
	Init_zlib();
	rb_provide("zlib");
	rb_provide("zlib.so");
	define_win32api();

	// Diagnostic des touches : montre comment le jeu lit les entrées (sections de
	// scripts qui parlent de clavier/Input, et le source de PSystem_Controls).
	// Diagnostic : section Main (où la mémoire s'épuise) et plus gros fichiers de Data/.
	static const char dump[] =
		"begin\n"
		" path = 'Data/Scripts.rxdata'\n"
		" (File.read('Game.ini') rescue '').each_line { |l| path = $1.strip.tr('\\\\', '/') if l =~ /^Scripts=(.*)/i }\n"
		" File.open(path, 'rb') { |f| Marshal.load(f) }.each do |sec|\n"
		"  code = Zlib::Inflate.inflate(sec[2]) rescue next\n"
		"  name = sec[1].to_s\n"
		"  ranges = { 'PSystem_System' => 1..40, 'SpriteWindow' => 1725..1760 }\n"
		"  n = 0\n"
		"  code.each_line do |l|\n"
		"   n += 1\n"
		"   r = ranges[name]\n"
		"   if (r && r.include?(n)) || l =~ /PkmnAnimations|pbLoadRxData|def load_data/\n"
		"    $stderr.puts('[src] %s:%d| %s' % [name, n, l.chomp])\n"
		"   end\n"
		"  end\n"
		" end\n"
		" files = Dir['Data/*'].map { |f| [File.size(f), f] rescue [0, f] }.sort.reverse\n"
		" $stderr.puts \"[data] #{files.size} fichiers, #{files.inject(0) { |t, x| t + x[0] } / 1024} Ko au total\"\n"
		" files[0, 15].each { |sz, f| $stderr.puts \"[data] #{sz / 1024} Ko #{f}\" }\n"
		"rescue Exception => e\n"
		" $stderr.puts \"[scripts] diagnostic impossible : #{e.class} #{e.message}\"\n"
		"end\n";
	int state = 0;
	rb_eval_string_protect(dump, &state);

	// Mesure mémoire : chaque chargement de données (load_data, Marshal.load) qui
	// fait grossir le tas de plus de 256 Ko est noté dans le journal.
	rb_define_global_function("mkxp3ds_heap_kb", (VALUE (*)(ANYARGS))mkxp3ds_heap_kb, 0);
	static const char memhook[] =
		"class Bitmap\n"
		" alias_method :mkxp3ds_orig_init, :initialize\n"
		" def initialize(*a)\n"
		"  before = mkxp3ds_heap_kb\n"
		"  mkxp3ds_orig_init(*a)\n"
		"  after = mkxp3ds_heap_kb\n"
		"  $stderr.puts \"[memoire] Bitmap.new(#{a.inspect[0, 60]}) #{width}x#{height} : +#{after - before} Ko (tas #{after / 1024} Mo)\" if after - before > 128\n"
		" end\n"
		"end\n"
		"class << Marshal\n"
		" alias_method :mkxp3ds_orig_load, :load\n"
		" def load(*a, &b)\n"
		"  before = mkxp3ds_heap_kb\n"
		"  r = mkxp3ds_orig_load(*a, &b)\n"
		"  after = mkxp3ds_heap_kb\n"
		"  if after - before > 256\n"
		"   src = a[0].respond_to?(:path) ? a[0].path : (a[0].is_a?(String) ? \"chaine #{a[0].size} o\" : a[0].class.to_s)\n"
		"   $stderr.puts \"[memoire] Marshal.load #{src} : +#{after - before} Ko (tas #{after / 1024} Mo) depuis #{caller[0..1].join(' < ')}\"\n"
		"  end\n"
		"  r\n"
		" end\n"
		"end\n";
	rb_eval_string_protect(memhook, &state);
	if (state)
		fprintf(stderr, "[memoire] hook Marshal.load impossible (%d)\n", state);

	// Test : fichier sd:/3ds/mkxp-z-3ds/nogc -> ramasse-miettes Ruby désactivé.
	if (access("/3ds/mkxp-z-3ds/nogc", F_OK) == 0) {
		rb_gc_disable();
		fprintf(stderr, "[ruby] ramasse-miettes DESACTIVE (fichier nogc)\n");
	} else {
		fprintf(stderr, "[ruby] ramasse-miettes actif (pas de fichier sd:/3ds/mkxp-z-3ds/nogc)\n");
	}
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
#ifdef MKXPZ_LEGACY_RUBY
	// Ruby 1.8 parcourt la pile C pour trouver les objets encore utilisés, à partir
	// de l'adresse notée par ruby_init(). Celle-ci est notée trop bas (cadre de
	// ruby_init) : les variables des cadres voisins, comme le texte du script en
	// cours d'exécution, n'étaient pas vues et le ramasse-miettes les libérait.
	// On note ici une adresse bien plus haute ; ruby_init() garde la plus haute.
	VALUE stack_top = Qnil;
	ruby_init_stack(&stack_top);
#endif
	step("SDL_Init");
	// SDL (et stb_image, qui décode les PNG) doit passer par nos malloc/free, qui
	// débordent en mémoire linéaire quand le tas de 96 Mo est plein : certains
	// tilesets font 30 Mo une fois décodés.
	SDL_SetMemoryFunctions(__wrap_malloc, __wrap_calloc, __wrap_realloc, __wrap_free);
	SDL_SetMainReady();
	if (SDL_Init(SDL_INIT_TIMER | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) < 0)
		return fail("SDL_Init", SDL_GetError());

	if (chdir(game_dir.c_str()) != 0)
		return fail("Dossier du jeu introuvable :", game_dir.c_str());
	printf("Dossier : sd:%s\n", game_dir.c_str());

	step("Config::read (mkxp.json, Game.ini)");
	Config conf;
	conf.read(argc, argv);
	// Le cache de chemins indexe tous les fichiers du jeu au démarrage (des milliers
	// pour Pokémon Z) : très lent sur la SD, et inutile car FAT32 ignore la casse.
	conf.pathCache = false;
	// La "fenêtre" est l'écran du haut : mkxp-z y met le jeu à l'échelle.
	conf.defScreenW = 400;
	conf.defScreenH = 240;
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
	// Liaisons boutons -> touches RGSS (keybindings.mkxl ou valeurs par défaut).
	// Sans ce message, Input n'a aucune liaison : aucun bouton n'est jamais enfoncé.
	rtData.bindingUpdateMsg.post(loadBindings(conf));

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

// Version .cia : cherche le PC qui attend le journal (3ds-test.py --cia), qui
// répond à « mkxp3ds? » envoyé en diffusion sur le port UDP 17492.
static void find_log_host()
{
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0)
		return;
	int yes = 1;
	setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &yes, sizeof yes);
	struct sockaddr_in bc = {};
	bc.sin_family = AF_INET;
	bc.sin_port = htons(17492);
	bc.sin_addr.s_addr = htonl(INADDR_BROADCAST);
	printf("Recherche du PC (journal)...\n");
	for (int i = 0; i < 12 && !__3dslink_host.s_addr; i++) {
		sendto(fd, "mkxp3ds?", 8, 0, (struct sockaddr *)&bc, sizeof bc);
		struct pollfd pfd = { fd, POLLIN, 0 };
		if (poll(&pfd, 1, 250) > 0) {
			char buf[16];
			struct sockaddr_in from;
			socklen_t len = sizeof from;
			int n = recvfrom(fd, buf, sizeof buf, 0, (struct sockaddr *)&from, &len);
			if (n >= 8 && !memcmp(buf, "mkxp3ds!", 8))
				__3dslink_host = from.sin_addr;
		}
	}
	close(fd);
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
	{
		// Journal sur le réseau vers le PC (tools/3ds-test.py) :
		// - lancé par 3dslink (.3dsx) : l'adresse du PC est connue ;
		// - installé en .cia : on demande au PC de se signaler (diffusion UDP).
		u32 *soc_buf = (u32 *)memalign(0x1000, 0x100000);
		if (soc_buf && R_SUCCEEDED(socInit(soc_buf, 0x100000))) {
			if (!__3dslink_host.s_addr)
				find_log_host();
			if (__3dslink_host.s_addr && link3dsConnectToHost(false, true) >= 0)
				net_log = true;
		}
	}
	if (!net_log && freopen(LOG_PATH, "w", stderr))
		setvbuf(stderr, NULL, _IONBF, 0);
	printf("Journal : %s\n", net_log ? "envoye au PC" : "sd:" LOG_PATH);
	fprintf(stderr, "mkxp-z-3ds %s\n", BUILD_ID);
	std::set_terminate(on_terminate);
	threadOnException(on_cpu_exception, exc_stack + sizeof(exc_stack), WRITE_DATA_TO_HANDLER_STACK);

	// Le Homebrew Launcher passe le chemin du .3dsx dans argv[0].
	if (argc > 0 && argv[0]) {
		std::string self = strip_device(argv[0]);
		size_t slash = self.rfind('/');
		if (slash != std::string::npos) {
			std::string dir = self.substr(0, slash);
			struct stat st;
			if (stat((dir + "/Game.ini").c_str(), &st) == 0)
				game_dir = dir;
		}
	}
	fprintf(stderr, "dossier du jeu : %s\n", game_dir.c_str());

	std::string arg0 = game_dir + "/Game.exe";
	char *args[] = { (char *)arg0.c_str(), nullptr };
	run(1, args);

	wait_start();
	SDL_Quit();
	gfxExit();
	return 0;
}
