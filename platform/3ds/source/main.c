// mkxp-z-3ds — jalon 0 : vérification de la toolchain et de la console.
// Ce programme ne lance encore aucun jeu : il affiche les infos système
// pour confirmer que le build CI produit un .3dsx qui tourne sur la console.

#include <3ds.h>
#include <stdio.h>

int main(void)
{
	gfxInitDefault();
	consoleInit(GFX_TOP, NULL);

	bool isNew3DS = false;
	APT_CheckNew3DS(&isNew3DS);

	printf("\x1b[1;1Hmkxp-z-3ds - jalon 0\n\n");
	printf("Toolchain devkitARM : OK\n");
	printf("Console             : %s\n", isNew3DS ? "New 3DS" : "Old 3DS");
	if (!isNew3DS)
		printf("\n\x1b[33mAttention : le port vise la New 3DS.\x1b[0m\n");
	printf("\nAppuie sur START pour quitter.\n");

	while (aptMainLoop()) {
		hidScanInput();
		if (hidKeysDown() & KEY_START)
			break;
		gfxFlushBuffers();
		gfxSwapBuffers();
		gspWaitForVBlank();
	}

	gfxExit();
	return 0;
}
