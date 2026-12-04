/* Shim theoraplay pour la 3DS : la lecture de vidéos (Graphics.play_movie) n'est pas
 * encore gérée. startDecode renvoie NULL, et mkxp-z ignore alors la vidéo. */
#ifndef MKXP3DS_THEORAPLAY_H
#define MKXP3DS_THEORAPLAY_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#define MKXPZ_THEORAPLAY_NO_THREAD 1
typedef enum { THEORAPLAY_VIDFMT_YV12, THEORAPLAY_VIDFMT_IYUV, THEORAPLAY_VIDFMT_RGB,
               THEORAPLAY_VIDFMT_RGBA } THEORAPLAY_VideoFormat;
typedef struct THEORAPLAY_Io {
	long (*read)(struct THEORAPLAY_Io *io, void *buf, long buflen);
	void (*close)(struct THEORAPLAY_Io *io);
	void *userdata;
} THEORAPLAY_Io;
typedef struct THEORAPLAY_Decoder THEORAPLAY_Decoder;
typedef struct THEORAPLAY_VideoFrame {
	unsigned int playms; double fps; unsigned int width, height;
	THEORAPLAY_VideoFormat format; unsigned char *pixels; struct THEORAPLAY_VideoFrame *next;
} THEORAPLAY_VideoFrame;
typedef struct THEORAPLAY_AudioPacket {
	unsigned int playms; int channels, freq, frames; float *samples;
	struct THEORAPLAY_AudioPacket *next;
} THEORAPLAY_AudioPacket;

static inline THEORAPLAY_Decoder *THEORAPLAY_startDecode(THEORAPLAY_Io *io, unsigned int maxframes,
	THEORAPLAY_VideoFormat vidfmt, void *allocator, int multithreaded)
{ (void)maxframes; (void)vidfmt; (void)allocator; (void)multithreaded; if (io && io->close) io->close(io); return NULL; }
static inline void THEORAPLAY_stopDecode(THEORAPLAY_Decoder *d) { (void)d; }
static inline int THEORAPLAY_pumpDecode(THEORAPLAY_Decoder *d, unsigned int n) { (void)d; (void)n; return 0; }
static inline int THEORAPLAY_isDecoding(THEORAPLAY_Decoder *d) { (void)d; return 0; }
static inline int THEORAPLAY_isInitialized(THEORAPLAY_Decoder *d) { (void)d; return 1; }
static inline int THEORAPLAY_hasVideoStream(THEORAPLAY_Decoder *d) { (void)d; return 0; }
static inline int THEORAPLAY_hasAudioStream(THEORAPLAY_Decoder *d) { (void)d; return 0; }
static inline unsigned int THEORAPLAY_availableVideo(THEORAPLAY_Decoder *d) { (void)d; return 0; }
static inline unsigned int THEORAPLAY_availableAudio(THEORAPLAY_Decoder *d) { (void)d; return 0; }
static inline const THEORAPLAY_AudioPacket *THEORAPLAY_getAudio(THEORAPLAY_Decoder *d) { (void)d; return NULL; }
static inline void THEORAPLAY_freeAudio(const THEORAPLAY_AudioPacket *p) { (void)p; }
static inline const THEORAPLAY_VideoFrame *THEORAPLAY_getVideo(THEORAPLAY_Decoder *d) { (void)d; return NULL; }
static inline void THEORAPLAY_freeVideo(const THEORAPLAY_VideoFrame *f) { (void)f; }
#ifdef __cplusplus
}
#endif
#endif
