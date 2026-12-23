// Maths. The game passes and returns float/double in integer registers ("softfp"), our code in
// VFP registers ("hardfp"), so every function with a float or double in its signature needs a
// wrapper marked SFP. The compiler then moves the values between the two kinds of register.
#include "bionic.h"
#include <math.h>
#include <stdlib.h>
#include <errno.h>

#define F1(name) SFP static float m_##name(float x) { return name(x); }
#define D1(name) SFP static double m_##name(double x) { return name(x); }
#define F2(name) SFP static float m_##name(float x, float y) { return name(x, y); }
#define D2(name) SFP static double m_##name(double x, double y) { return name(x, y); }

F1(acosf) F1(atanf) F1(ceilf) F1(floorf) F1(roundf) F1(sinf) F1(tanf)
F2(atan2f) F2(fmaxf) F2(fminf) F2(fmodf) F2(powf)
D1(ceil) D1(exp) D1(floor) D1(log) D1(log10) D1(round) D1(trunc)
D2(fmod) D2(pow)

SFP static long m_lroundf(float x) { return lroundf(x); }
SFP static double m_modf(double x, double *ip) { return modf(x, ip); }
SFP static float m_modff(float x, float *ip) { return modff(x, ip); }
SFP static void m_sincosf(float x, float *s, float *c) { *s = sinf(x); *c = cosf(x); }

SFP static double m_atof(const char *s) { return strtod(s, NULL); }
SFP static double m_strtod(const char *s, char **end) {
    errno = 0;
    double v = strtod(s, end);
    if (errno) bionic_errno_from_host_now();
    return v;
}

const SymEntry g_bionic_math_syms[] = {
    SYM_AS("acosf", m_acosf), SYM_AS("atanf", m_atanf), SYM_AS("ceilf", m_ceilf), SYM_AS("floorf", m_floorf),
    SYM_AS("roundf", m_roundf), SYM_AS("sinf", m_sinf), SYM_AS("tanf", m_tanf),
    SYM_AS("atan2f", m_atan2f), SYM_AS("fmaxf", m_fmaxf), SYM_AS("fminf", m_fminf), SYM_AS("fmodf", m_fmodf),
    SYM_AS("powf", m_powf),
    SYM_AS("ceil", m_ceil), SYM_AS("exp", m_exp), SYM_AS("floor", m_floor), SYM_AS("log", m_log),
    SYM_AS("log10", m_log10), SYM_AS("round", m_round), SYM_AS("trunc", m_trunc),
    SYM_AS("fmod", m_fmod), SYM_AS("pow", m_pow),
    SYM_AS("lroundf", m_lroundf), SYM_AS("modf", m_modf), SYM_AS("modff", m_modff), SYM_AS("sincosf", m_sincosf),
    SYM_AS("atof", m_atof), SYM_AS("strtod", m_strtod),
    SYM_END
};
