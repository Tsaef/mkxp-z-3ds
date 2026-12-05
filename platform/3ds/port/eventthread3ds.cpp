// EventThread pour la 3DS.
// Sur PC, mkxp-z a un thread d'événements SDL (fenêtre, clavier, manette) et un thread
// RGSS. Sur 3DS, tout tourne sur le thread principal : notifyFrame(), appelé à chaque
// Graphics.update, lit directement les touches (HID) et remplit les états d'entrée
// que lit la classe Input de mkxp-z (comme une manette SDL).

#include "eventthread.h"

#include <3ds.h>
#include <stdio.h>
#include <string.h>
#include <malloc.h>

uint8_t EventThread::keyStates[SDL_NUM_SCANCODES];
EventThread::ControllerState EventThread::controllerState;
EventThread::MouseState EventThread::mouseState;
EventThread::TouchState EventThread::touchState;
SDL_atomic_t EventThread::verticalScrollDistance;

// Défini par main3ds.cpp : permet de demander l'arrêt (bouton HOME > Fermer).
extern RGSSThreadData *mkxp3ds_rtData;

bool EventThread::allocUserEvents() { return true; }

EventThread::EventThread()
    : fullscreen(true), showCursor(false), ctrl(nullptr), textInputLock(SDL_CreateMutex())
{
	memset(keyStates, 0, sizeof(keyStates));
	memset(&controllerState, 0, sizeof(controllerState));
	memset(&mouseState, 0, sizeof(mouseState));
	memset(&touchState, 0, sizeof(touchState));
}

EventThread::~EventThread() { SDL_DestroyMutex(textInputLock); }

void EventThread::process(RGSSThreadData &) {}
void EventThread::cleanup() {}
void EventThread::resetInputStates() {}
void EventThread::setFullscreen(SDL_Window *, bool) {}
void EventThread::updateCursorState(bool, const SDL_Rect &) {}
void EventThread::cursorTimer() {}
int EventThread::eventFilter(void *, SDL_Event *) { return 1; }

void EventThread::requestTerminate()
{
	if (mkxp3ds_rtData)
		mkxp3ds_rtData->rqTerm.set();
}
void EventThread::requestFullscreenMode(bool) {}
void EventThread::requestWindowResize(int, int) {}
void EventThread::requestWindowReposition(int, int) {}
void EventThread::requestWindowCenter() {}
void EventThread::requestWindowRename(const char *) {}
void EventThread::requestShowCursor(bool) {}
void EventThread::requestTextInputMode(bool) {}
void EventThread::requestSettingsMenu() {}

void EventThread::showMessageBox(const char *body, int)
{
	// Pas de boîte de dialogue : message sur la console du bas, START pour continuer.
	printf("\n\x1b[33m%s\x1b[0m\n(START pour continuer)\n", body);
	while (aptMainLoop()) {
		hidScanInput();
		if (hidKeysDown() & KEY_START)
			break;
		gspWaitForVBlank();
	}
}

bool EventThread::getFullscreen() const { return true; }
bool EventThread::getShowCursor() const { return false; }
bool EventThread::getControllerConnected() const { return true; }
SDL_GameController *EventThread::controller() const { return ctrl; }

static void set_button(SDL_GameControllerButton b, u32 held, u32 key)
{
	EventThread::controllerState.buttons[b] = (held & key) != 0;
}

void EventThread::notifyFrame()
{
	if (!aptMainLoop()) {
		requestTerminate();
		return;
	}

	// Ligne d'état (phase A, pas encore de rendu) : images rendues par le jeu et
	// mémoire libre, pour voir que les scripts tournent.
	static unsigned frames = 0;
	if (++frames % 30 == 0) {
		// newlib réserve tout le tas au démarrage : on mesure l'occupation réelle
		// (mallinfo) et la mémoire linéaire libre (textures GPU).
		struct mallinfo mi = mallinfo();
		extern char *fake_heap_start, *fake_heap_end;
		unsigned heap_mb = (unsigned)((fake_heap_end - fake_heap_start) >> 20);
		unsigned used_mb = (unsigned)(mi.uordblks >> 20);
		unsigned lin_mb = (unsigned)(linearSpaceFree() >> 20);
		printf("\x1b[s\x1b[30;1H\x1b[36mupdate %u  tas %u/%u Mo  GPU libre %u Mo\x1b[0m \x1b[u",
		       frames, used_mb, heap_mb, lin_mb);
		if (frames % 600 == 0)
		{
			extern unsigned mkxp3ds_gl_draws;
			extern unsigned mkxp3ds_gl_tex_lin_kb, mkxp3ds_gl_tex_vram_kb;
			fprintf(stderr, "[stats] Graphics.update=%u tas=%u/%u Mo lineaire libre=%u Mo dessins=%u "
			        "textures lineaire=%u Ko VRAM=%u Ko\n",
			        frames, used_mb, heap_mb, lin_mb, mkxp3ds_gl_draws, mkxp3ds_gl_tex_lin_kb,
			        mkxp3ds_gl_tex_vram_kb);
		}
		fflush(stdout);
	}

	hidScanInput();
	u32 held = hidKeysHeld();

	// Boutons 3DS -> manette SDL (mêmes positions que sur une manette Xbox/Switch).
	set_button(SDL_CONTROLLER_BUTTON_A, held, KEY_A);
	set_button(SDL_CONTROLLER_BUTTON_B, held, KEY_B);
	set_button(SDL_CONTROLLER_BUTTON_X, held, KEY_X);
	set_button(SDL_CONTROLLER_BUTTON_Y, held, KEY_Y);
	set_button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER, held, KEY_L);
	set_button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, held, KEY_R);
	set_button(SDL_CONTROLLER_BUTTON_START, held, KEY_START);
	set_button(SDL_CONTROLLER_BUTTON_BACK, held, KEY_SELECT);
	set_button(SDL_CONTROLLER_BUTTON_DPAD_UP, held, KEY_DUP);
	set_button(SDL_CONTROLLER_BUTTON_DPAD_DOWN, held, KEY_DDOWN);
	set_button(SDL_CONTROLLER_BUTTON_DPAD_LEFT, held, KEY_DLEFT);
	set_button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT, held, KEY_DRIGHT);

	// Clavier virtuel : les jeux Essentials lisent souvent le clavier directement
	// (Input.pressex? / touches configurables), pas la manette.
	static const struct { u32 key; SDL_Scancode sc[3]; } kb[] = {
		{ KEY_A, { SDL_SCANCODE_C, SDL_SCANCODE_RETURN, SDL_SCANCODE_SPACE } },  // valider
		{ KEY_B, { SDL_SCANCODE_X, SDL_SCANCODE_ESCAPE, SDL_SCANCODE_UNKNOWN } }, // annuler / menu
		{ KEY_X, { SDL_SCANCODE_Z, SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN } }, // action spéciale
		{ KEY_Y, { SDL_SCANCODE_LSHIFT, SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN } },
		{ KEY_L, { SDL_SCANCODE_Q, SDL_SCANCODE_PAGEUP, SDL_SCANCODE_UNKNOWN } },
		{ KEY_R, { SDL_SCANCODE_W, SDL_SCANCODE_PAGEDOWN, SDL_SCANCODE_UNKNOWN } },
		{ KEY_START, { SDL_SCANCODE_RETURN, SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN } },
		{ KEY_SELECT, { SDL_SCANCODE_ESCAPE, SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN } },
		{ KEY_UP, { SDL_SCANCODE_UP, SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN } },
		{ KEY_DOWN, { SDL_SCANCODE_DOWN, SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN } },
		{ KEY_LEFT, { SDL_SCANCODE_LEFT, SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN } },
		{ KEY_RIGHT, { SDL_SCANCODE_RIGHT, SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN } },
	};
	for (const auto &m : kb)
		for (SDL_Scancode sc : m.sc)
			if (sc != SDL_SCANCODE_UNKNOWN)
				keyStates[sc] = 0;
	for (const auto &m : kb)
		if (held & m.key)
			for (SDL_Scancode sc : m.sc)
				if (sc != SDL_SCANCODE_UNKNOWN)
					keyStates[sc] = 1;
	static u32 last_held = 0;
	if (held != last_held) {
		extern unsigned mkxp3ds_gl_draws;
		fprintf(stderr, "[touches] %08lx (image %u, dessins %u)\n", (unsigned long)held, frames,
		        mkxp3ds_gl_draws);
		last_held = held;
	}

	// Stick circulaire (+-156 environ) -> axes SDL (+-32767), Y vers le bas.
	circlePosition cp;
	hidCircleRead(&cp);
	controllerState.axes[SDL_CONTROLLER_AXIS_LEFTX] = cp.dx * 210;
	controllerState.axes[SDL_CONTROLLER_AXIS_LEFTY] = -cp.dy * 210;
	controllerState.axes[SDL_CONTROLLER_AXIS_TRIGGERLEFT] = (held & KEY_ZL) ? 32767 : 0;
	controllerState.axes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT] = (held & KEY_ZR) ? 32767 : 0;
}

void EventThread::notifyGameScreenChange(const SDL_Rect &) {}
void EventThread::lockText(bool lock)
{
	lock ? SDL_LockMutex(textInputLock) : SDL_UnlockMutex(textInputLock);
}

/* SyncPoint : repris tel quel de eventthread.cpp (pas de dépendance à la fenêtre). */
void SyncPoint::haltThreads()
{
	if (mainSync.locked)
		return;
	reply.lock();
	mainSync.lock();
	reply.waitForUnlock();
	secondSync.lock();
}
void SyncPoint::resumeThreads()
{
	if (!mainSync.locked)
		return;
	mainSync.unlock(false);
	secondSync.unlock(true);
}
bool SyncPoint::mainSyncLocked() { return mainSync.locked; }
void SyncPoint::waitMainSync()
{
	reply.unlock(false);
	mainSync.waitForUnlock();
}
void SyncPoint::passSecondarySync()
{
	if (!secondSync.locked)
		return;
	secondSync.waitForUnlock();
}
SyncPoint::Util::Util()
{
	mut = SDL_CreateMutex();
	cond = SDL_CreateCond();
}
SyncPoint::Util::~Util()
{
	SDL_DestroyCond(cond);
	SDL_DestroyMutex(mut);
}
void SyncPoint::Util::lock() { locked.set(); }
void SyncPoint::Util::unlock(bool multi)
{
	locked.clear();
	if (multi)
		SDL_CondBroadcast(cond);
	else
		SDL_CondSignal(cond);
}
void SyncPoint::Util::waitForUnlock()
{
	SDL_LockMutex(mut);
	while (locked)
		SDL_CondWait(cond, mut);
	SDL_UnlockMutex(mut);
}
