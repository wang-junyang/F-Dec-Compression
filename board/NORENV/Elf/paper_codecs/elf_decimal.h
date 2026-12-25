/* Adapted from the Elf and SElf* Java implementation by Spatio-Temporal Lab.
 * Included by permission for noncommercial use only, not under Apache-2.0.
 * See LICENSES/Elf-SElfStar.txt for attribution, sources and scope.
 */
#ifndef ELF_DECIMAL_H
#define ELF_DECIMAL_H

/* Decimal helpers shared by the ports of the two upstream Elf64Utils classes. */
static inline double elf_power10(int i)
{
    static const double positive[] = {
        1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10,
        1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20
    };
    static const double negative[] = {
        1e0, 1e-1, 1e-2, 1e-3, 1e-4, 1e-5, 1e-6, 1e-7, 1e-8, 1e-9, 1e-10,
        1e-11, 1e-12, 1e-13, 1e-14, 1e-15, 1e-16, 1e-17, 1e-18, 1e-19, 1e-20
    };
    if (i >= 0 && i <= 20) return positive[i];
    if (i < 0 && i >= -20) return negative[-i];
    char text[24];
    snprintf(text, sizeof(text), "1e%d", i);
    return strtod(text, NULL);
}

static inline int elf_sp(double v, bool *exact)
{
    *exact = false;
    if (v >= 1) {
        for (int i = 0; i < 9; i++)
            if (v < elf_power10(i + 1)) return i;
    } else {
        for (int i = 1; i <= 10; i++) {
            double threshold = elf_power10(-i);
            if (v >= threshold) {
                *exact = v == threshold;
                return -i;
            }
        }
    }
    int sp = ilog10(v);
    /* Both upstream implementations use log10(v) rather than v here. */
#ifndef NO_LIBM
    *exact = log10(v) == sp;
#else
    *exact = v == elf_power10(sp);
#endif
    return sp;
}

static inline void elf_alpha_beta(double v, int last, int first_digits, int *alpha, int *beta_star)
{
    v = fabs(v);
    bool exact;
    int sp = elf_sp(v, &exact);
    int i = last == UINT8_MAX ? first_digits - sp - 1
          : last == 0 ? (sp >= 0 ? 1 : -sp)
          : last > sp + 2 ? last - sp - 1 : 1;
    /* There is no terminating Java search if the initial scaled value is
     * already too large for a long. Do not cast an out-of-range double in C. */
    int beta = 17;
    for (; i >= 0; i++) {
        double scale = elf_power10(i);
        double scaled = v * scale;
        if (!(scaled < 0x1p63)) break;
        int64_t integer = (int64_t) scaled;
        if (scaled != integer) continue;
        if (scaled / scale != v) break;
        while (i > 0 && integer % 10 == 0) {
            i--;
            integer /= 10;
        }
        beta = sp + i + 1;
        break;
    }
    *alpha = beta - sp - 1;
    *beta_star = exact ? 0 : beta;
}

static inline int elf_falpha(int k)
{
    static const int8_t table[] = {
        0, 4, 7, 10, 14, 17, 20, 24, 27, 30, 34, 37, 40, 44, 47, 50, 54, 57, 60, 64, 67
    };
    return k >= 0 && k < (int) sizeof(table) ? table[k] : (int) ceil(k * LOG2_10);
}

static inline double elf_restore_decimal(uint64_t bits, int beta_star)
{
    double v = bit_cast_u64_to_double(bits);
    bool exact;
    int sp = elf_sp(fabs(v), &exact);
    if (beta_star == 0) return v < 0 ? -elf_power10(sp + 1) : elf_power10(sp + 1);
    double scale = elf_power10(beta_star - sp - 1);
    return (v < 0 ? floor(v * scale) : ceil(v * scale)) / scale;
}

#endif
