#ifndef TW_AUDIOTEST_H
#define TW_AUDIOTEST_H

/* The --audiotest sequence. Opens audio itself, blocks for about a minute,
 * shuts audio down. Returns 0 if audio opened, 1 if it would run silent. */
int audio_selftest(void);

#endif /* TW_AUDIOTEST_H */
