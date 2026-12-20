/*
 * features.h - compile-time feature switches for the runtime.
 *
 * Every switch is off unless the build enables it with -D on the command
 * line (or in platformio.ini), so an image contains exactly the features it
 * asks for and no code has to be deleted to leave something out.
 *
 * A disabled feature is not compiled and not linked; (features) reports the
 * enabled set so Scheme code can cond-expand on it.
 */
#ifndef LISP_FEATURES_H
#define LISP_FEATURES_H

/* ------------------------------------------------------------------ */
/* Hardware modules                                                    */
/* ------------------------------------------------------------------ */
#ifndef LISP_FEATURE_WIFI
#define LISP_FEATURE_WIFI 0
#endif
#ifndef LISP_FEATURE_NET
#define LISP_FEATURE_NET 0
#endif
#ifndef LISP_FEATURE_GPIO
#define LISP_FEATURE_GPIO 0
#endif
#ifndef LISP_FEATURE_ADC
#define LISP_FEATURE_ADC 0
#endif
#ifndef LISP_FEATURE_PWM
#define LISP_FEATURE_PWM 0
#endif
#ifndef LISP_FEATURE_FS
#define LISP_FEATURE_FS 0
#endif

/* ------------------------------------------------------------------ */
/* Math features                                                       */
/* ------------------------------------------------------------------ */
#ifndef LISP_FEATURE_TRANSCENDENTAL
#define LISP_FEATURE_TRANSCENDENTAL 0
#endif
#ifndef LISP_FEATURE_EXACT_DIVISION
#define LISP_FEATURE_EXACT_DIVISION 0
#endif
#ifndef LISP_FEATURE_RATIONALIZE
#define LISP_FEATURE_RATIONALIZE 0
#endif
#ifndef LISP_FEATURE_COMPLEX
#define LISP_FEATURE_COMPLEX 0
#endif

#endif
