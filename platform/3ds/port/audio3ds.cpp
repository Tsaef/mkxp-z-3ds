// Audio 3DS : stub muet pour la phase A (mkxp-z sans rendu ni son).
// Sera remplacé par une implémentation ndsp / SDL audio.
#include "audio.h"

Audio::Audio(RGSSThreadData &) : p(nullptr) {}
Audio::~Audio() {}

void Audio::bgmPlay(const char *, int, int, double, int) {}
void Audio::bgmStop(int) {}
void Audio::bgmFade(int, int) {}
int Audio::bgmGetVolume(int) { return 100; }
void Audio::bgmSetVolume(int, int) {}
void Audio::bgsPlay(const char *, int, int, double) {}
void Audio::bgsStop() {}
void Audio::bgsFade(int) {}
void Audio::mePlay(const char *, int, int) {}
void Audio::meStop() {}
void Audio::meFade(int) {}
void Audio::sePlay(const char *, int, int) {}
void Audio::seStop() {}
void Audio::setupMidi() {}
double Audio::bgmPos(int) { return 0; }
double Audio::bgsPos() { return 0; }
void Audio::reset() {}
