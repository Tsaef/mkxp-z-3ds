// mkxp-z-3ds — jalon 1 : interpréteur Ruby 3.1 embarqué.
// Démarre la VM Ruby et exécute un petit script de test sur l'écran du haut.

#include <3ds.h>
#include <stdio.h>
#include <ruby.h>

// La pile par défaut d'une appli 3DS (32 Ko) est bien trop petite pour Ruby.
u32 __stacksize__ = 1024 * 1024;

static const char *test_script =
	"puts \"Ruby #{RUBY_VERSION} (#{RUBY_PLATFORM})\"\n"
	"puts \"1 + 2 = #{1 + 2}\"\n"
	"puts \"Fibo : #{(1..10).inject([0, 1]) { |f, _| f << f[-1] + f[-2] }.take(10).join(' ')}\"\n"
	"h = { 'Bulbizarre' => 1, 'Salameche' => 4, 'Carapuce' => 7 }\n"
	"puts \"Hash : #{h.map { |k, v| \"#{k}=#{v}\" }.join(', ')}\"\n"
	"puts \"Marshal : #{Marshal.load(Marshal.dump([1, 'deux', :trois])).inspect}\"\n"
	"puts \"pack : #{[1, 2, 3].pack('C*').unpack('C*').inspect}\"\n"
	"GC.start\n"
	"puts \"GC : #{GC.count} passes\"\n"
	"t = Thread.new { 21 * 2 }\n"
	"puts \"Thread : #{t.value}\"\n"
	"f = Fiber.new { Fiber.yield 1; 2 }\n"
	"puts \"Fiber : #{f.resume} #{f.resume}\"\n";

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
		// (Marshal.load, Array#pack, Kernel#tap...) et le prélude. Sans ça,
		// seule la partie C de la bibliothèque standard existe.
		char *opts[] = { (char *)"mkxp-z-3ds", (char *)"-e", (char *)"", NULL };
		ruby_options(3, opts);

		// La sortie n'est pas un terminal : sans sync, les puts restent en tampon.
		rb_eval_string("$stdout.sync = true; $stderr.sync = true");

		int state = 0;
		rb_eval_string_protect(test_script, &state);
		if (state) {
			VALUE err = rb_errinfo();
			rb_set_errinfo(Qnil);
			VALUE msg = rb_funcall(err, rb_intern("full_message"), 0);
			printf("\x1b[31mErreur Ruby :\x1b[0m\n%s\n", StringValueCStr(msg));
		} else {
			printf("\n\x1b[32mRuby : OK\x1b[0m\n");
		}
		fflush(stdout);
	}
}

int main(void)
{
	gfxInitDefault();
	consoleInit(GFX_TOP, NULL);

	bool isNew3DS = false;
	APT_CheckNew3DS(&isNew3DS);

	printf("mkxp-z-3ds - jalon 1 (%s)\n\n", isNew3DS ? "New 3DS" : "Old 3DS");
	run_ruby();
	printf("\nAppuie sur START pour quitter.\n");

	while (aptMainLoop()) {
		hidScanInput();
		if (hidKeysDown() & KEY_START)
			break;
		gfxFlushBuffers();
		gfxSwapBuffers();
		gspWaitForVBlank();
	}

	// Pas de ruby_cleanup : on quitte directement, la mémoire est libérée par le système.
	gfxExit();
	return 0;
}
