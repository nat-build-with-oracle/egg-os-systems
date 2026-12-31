// Made by tools/a53-order.py, which also says what this is: change that, not this
#define DOTS_A53                                             /* 64 clocks in the model */ \
    ".balign 16\n 1:\n ldr d7, [%[ink], 32]\n add %[dot0], %[dots], %[at]\n ldr d0, [%[ink], 0]\n add %[at], %[at], 64\n ldr %[t2], [%[ink], 24]\n " \
    "ldr %[t0], [%[ink], 8]\n ldr d1, [%[ink], 16]\n ldr %[t1], [%[dot0], 8]\n and %[at], %[at], 2047\n ldr %[t3], [%[dot0], 24]\n " \
    "add %[dot1], %[dots], %[at]\n ldr d3, [%[dot0], 16]\n ldr d2, [%[dot0], 0]\n ins v0.d[1], %[t0]\n ldr %[t5], [%[dot0], 40]\n " \
    "ins v1.d[1], %[t2]\n ldr d9, [%[dot0], 32]\n ins v3.d[1], %[t3]\n ldr d15, [%[ink], 80]\n ins v2.d[1], %[t1]\n ldr %[t4], [%[ink], 40]\n " \
    "ins v9.d[1], %[t5]\n ldr d10, [%[dot0], 48]\n ldr %[t1], [%[dot0], 56]\n add v1.2d, v1.2d, v3.2d\n ldr %[t0], [%[ink], 56]\n " \
    "add v0.2d, v0.2d, v2.2d\n ins v7.d[1], %[t4]\n ldr d8, [%[ink], 48]\n ins v10.d[1], %[t1]\n ldr d14, [%[ink], 64]\n uzp1 v5.4s, v0.4s, v1.4s\n " \
    "ldr %[t2], [%[ink], 72]\n ldr d17, [%[dot1], 16]\n add v7.2d, v7.2d, v9.2d\n ins v8.d[1], %[t0]\n ldr d16, [%[dot1], 0]\n " \
    "ldr %[t3], [%[dot1], 8]\n shrn v4.2s, v0.2d, 25\n ushr v5.4s, v5.4s, 4\n ldr %[t0], [%[ink], 104]\n ldr d21, [%[ink], 96]\n " \
    "add v8.2d, v8.2d, v10.2d\n add %[at], %[at], 64\n ins v16.d[1], %[t3]\n shrn v11.2s, v7.2d, 25\n ldr %[t5], [%[dot1], 24]\n " \
    "ldr %[t1], [%[dot1], 40]\n shrn2 v4.4s, v1.2d, 25\n ldr d23, [%[dot1], 32]\n ins v14.d[1], %[t2]\n ins v17.d[1], %[t5]\n " \
    "shrn2 v11.4s, v8.2d, 25\n ldr %[t2], [%[ink], 120]\n add v14.2d, v14.2d, v16.2d\n ldr d24, [%[dot1], 48]\n ldr d22, [%[ink], 112]\n " \
    "sli v5.4s, v4.4s, 8\n ldr %[t4], [%[ink], 88]\n ushr v6.4s, v4.4s, 21\n ins v23.d[1], %[t1]\n ldr %[t3], [%[dot1], 56]\n " \
    "add %[ink], %[ink], 128\n ins v21.d[1], %[t0]\n ins v15.d[1], %[t4]\n ins v24.d[1], %[t3]\n ins v22.d[1], %[t2]\n ushr v13.4s, v11.4s, 21\n " \
    "shrn v18.2s, v14.2d, 25\n add v15.2d, v15.2d, v17.2d\n uzp1 v12.4s, v7.4s, v8.4s\n add v21.2d, v21.2d, v23.2d\n uzp1 v19.4s, v14.4s, v15.4s\n " \
    "ushr v12.4s, v12.4s, 4\n shrn2 v18.4s, v15.2d, 25\n add v22.2d, v22.2d, v24.2d\n sli v5.4s, v6.4s, 16\n shrn v25.2s, v21.2d, 25\n " \
    "ushr v19.4s, v19.4s, 4\n and %[at], %[at], 2047\n uzp1 v26.4s, v21.4s, v22.4s\n shrn2 v25.4s, v22.2d, 25\n subs %[pairs], %[pairs], 1\n " \
    "sli v12.4s, v11.4s, 8\n ushr v26.4s, v26.4s, 4\n ushr v20.4s, v18.4s, 21\n ushr v27.4s, v25.4s, 21\n str q5, [%[to], 0]\n " \
    "sli v26.4s, v25.4s, 8\n sli v19.4s, v18.4s, 8\n sli v12.4s, v13.4s, 16\n sli v26.4s, v27.4s, 16\n sli v19.4s, v20.4s, 16\n " \
    "str q12, [%[to], 16]\n str q26, [%[to], 48]\n str q19, [%[to], 32]\n add %[to], %[to], 64\n b.ne 1b\n "
#define BAND_A53                                             /* 40 clocks in the model */ \
    ".balign 16\n 1:\n fmla v5.4s, v17.4s, v12.s[0]\n add %[at], %[at], 16\n fmla v0.4s, v16.4s, v8.s[0]\n fmla v4.4s, v16.4s, v12.s[0]\n " \
    "prfm pldl1keep, [%[w], 576]\n fmla v1.4s, v17.4s, v8.s[0]\n fmla v7.4s, v17.4s, v14.s[0]\n cmp %[at], %[end]\n fmla v3.4s, v17.4s, v10.s[0]\n " \
    "fmla v0.4s, v18.4s, v8.s[1]\n prfm pldl1keep, [%[w], 512]\n fmla v2.4s, v16.4s, v10.s[0]\n fmla v4.4s, v18.4s, v12.s[1]\n " \
    "add %[w], %[w], 128\n csel %[at], xzr, %[at], eq\n fmla v3.4s, v19.4s, v10.s[1]\n fmla v6.4s, v16.4s, v14.s[0]\n fmla v1.4s, v19.4s, v8.s[1]\n " \
    "csel %[w], %[begin], %[w], eq\n fmla v5.4s, v19.4s, v12.s[1]\n fmla v0.4s, v20.4s, v9.s[0]\n fmla v2.4s, v18.4s, v10.s[1]\n " \
    "add %[half], %[at], 8\n fmla v4.4s, v20.4s, v13.s[0]\n fmla v1.4s, v21.4s, v9.s[0]\n ldr d16, [%[w], 0]\n fmla v6.4s, v18.4s, v14.s[1]\n " \
    "ldr d18, [%[w], 32]\n fmla v7.4s, v19.4s, v14.s[1]\n ldr %[t1], [%[w], 24]\n ldr %[t3], [%[w], 56]\n fmla v2.4s, v20.4s, v11.s[0]\n " \
    "fmla v0.4s, v22.4s, v9.s[1]\n ldr d19, [%[w], 48]\n fmla v6.4s, v20.4s, v15.s[0]\n ldr d14, [%[x3], %[at]]\n ldr %[t2], [%[w], 40]\n " \
    "fmla v1.4s, v23.4s, v9.s[1]\n fmla v5.4s, v21.4s, v13.s[0]\n ldr d17, [%[w], 16]\n ldr d20, [%[w], 64]\n fmla v7.4s, v21.4s, v15.s[0]\n " \
    "ins v19.d[1], %[t3]\n ldr d10, [%[x1], %[at]]\n ldr d9, [%[x0], %[half]]\n ins v17.d[1], %[t1]\n ins v18.d[1], %[t2]\n ldr %[t0], [%[w], 8]\n " \
    "fmla v3.4s, v21.4s, v11.s[0]\n ldr %[t3], [%[w], 120]\n fmla v7.4s, v23.4s, v15.s[1]\n ldr d12, [%[x2], %[at]]\n ldr d21, [%[w], 80]\n " \
    "fmla v4.4s, v22.4s, v13.s[1]\n ldr d8, [%[x0], %[at]]\n ins v16.d[1], %[t0]\n fmla v2.4s, v22.4s, v11.s[1]\n ldr %[t1], [%[w], 88]\n " \
    "ldr %[t0], [%[w], 72]\n fmla v3.4s, v23.4s, v11.s[1]\n fmla v5.4s, v23.4s, v13.s[1]\n ldr d23, [%[w], 112]\n fmla v6.4s, v22.4s, v15.s[1]\n " \
    "ldr %[t2], [%[w], 104]\n ldr d22, [%[w], 96]\n ins v20.d[1], %[t0]\n ins v23.d[1], %[t3]\n ldr d11, [%[x1], %[half]]\n " \
    "ldr d13, [%[x2], %[half]]\n ins v21.d[1], %[t1]\n ldr d15, [%[x3], %[half]]\n ins v22.d[1], %[t2]\n b.ne 1b\n "
#define HALVES_A53                                             /* 97 clocks in the model */ \
    ".balign 16\n 1:\n add %[y0], %[x2], %[at]\n add v26.16b, v16.16b, v25.16b\n ldr d21, [%[y0], 16]\n add v27.16b, v17.16b, v24.16b\n " \
    "ldr %[half], [%[y0], 8]\n add v29.16b, v18.16b, v25.16b\n add v30.16b, v19.16b, v24.16b\n ldr d20, [%[y0], 0]\n ldr %[y1], [%[y0], 24]\n " \
    "smull v28.8h, v26.8b, v27.8b\n smlal2 v28.8h, v26.16b, v27.16b\n add %[y0], %[x3], %[at]\n ins v20.d[1], %[half]\n ldr %[next], [%[w], 40]\n " \
    "smull v31.8h, v29.8b, v30.8b\n ldr %[y3], [%[y0], 24]\n ldr d23, [%[y0], 16]\n smlal2 v31.8h, v29.16b, v30.16b\n " \
    "add v26.16b, v20.16b, v25.16b\n ldr d22, [%[y0], 0]\n ins v21.d[1], %[y1]\n ldr %[y2], [%[y0], 8]\n ins v23.d[1], %[y3]\n " \
    "sadalp v4.4s, v31.8h\n ins v22.d[1], %[y2]\n ldr %[half], [%[w], 56]\n add v30.16b, v23.16b, v24.16b\n add v27.16b, v21.16b, v24.16b\n " \
    "add v29.16b, v22.16b, v25.16b\n ldr d24, [%[w], 32]\n sadalp v0.4s, v28.8h\n smull v28.8h, v26.8b, v27.8b\n add %[at], %[at], 32\n " \
    "ldr d25, [%[w], 48]\n ins v24.d[1], %[next]\n cmp %[at], %[wide]\n smull v31.8h, v29.8b, v30.8b\n smlal2 v31.8h, v29.16b, v30.16b\n " \
    "smlal2 v28.8h, v26.16b, v27.16b\n ins v25.d[1], %[half]\n add v27.16b, v17.16b, v24.16b\n prfm pldl1keep, [%[w], 576]\n " \
    "add v30.16b, v19.16b, v24.16b\n add v26.16b, v16.16b, v25.16b\n prfm pldl1keep, [%[w], 512]\n add v29.16b, v18.16b, v25.16b\n " \
    "sadalp v8.4s, v28.8h\n sadalp v12.4s, v31.8h\n smull v31.8h, v29.8b, v30.8b\n ldr %[y3], [%[w], 104]\n smull v28.8h, v26.8b, v27.8b\n " \
    "smlal2 v31.8h, v29.16b, v30.16b\n ldr %[y1], [%[w], 72]\n ldr %[y2], [%[w], 88]\n add v30.16b, v23.16b, v24.16b\n " \
    "smlal2 v28.8h, v26.16b, v27.16b\n add v27.16b, v21.16b, v24.16b\n ldr d24, [%[w], 64]\n sadalp v5.4s, v31.8h\n add v26.16b, v20.16b, v25.16b\n " \
    "ins v24.d[1], %[y1]\n add v29.16b, v22.16b, v25.16b\n sadalp v1.4s, v28.8h\n ldr d25, [%[w], 80]\n smull v28.8h, v26.8b, v27.8b\n " \
    "smlal2 v28.8h, v26.16b, v27.16b\n add v27.16b, v17.16b, v24.16b\n ins v25.d[1], %[y2]\n smull v31.8h, v29.8b, v30.8b\n " \
    "smlal2 v31.8h, v29.16b, v30.16b\n add v29.16b, v18.16b, v25.16b\n add v26.16b, v16.16b, v25.16b\n csel %[at], xzr, %[at], eq\n " \
    "add v30.16b, v19.16b, v24.16b\n sadalp v13.4s, v31.8h\n sadalp v9.4s, v28.8h\n smull v31.8h, v29.8b, v30.8b\n smull v28.8h, v26.8b, v27.8b\n " \
    "ldr %[next], [%[w], 120]\n smlal2 v31.8h, v29.16b, v30.16b\n add %[y0], %[x0], %[at]\n smlal2 v28.8h, v26.16b, v27.16b\n " \
    "add v26.16b, v20.16b, v25.16b\n add v30.16b, v23.16b, v24.16b\n add v29.16b, v22.16b, v25.16b\n add v27.16b, v21.16b, v24.16b\n " \
    "ldr d24, [%[w], 96]\n sadalp v2.4s, v28.8h\n sadalp v6.4s, v31.8h\n ldr d25, [%[w], 112]\n smull v28.8h, v26.8b, v27.8b\n " \
    "smlal2 v28.8h, v26.16b, v27.16b\n ldr %[half], [%[y0], 8]\n ins v25.d[1], %[next]\n smull v31.8h, v29.8b, v30.8b\n ins v24.d[1], %[y3]\n " \
    "add v26.16b, v16.16b, v25.16b\n ldr %[y1], [%[y0], 24]\n sadalp v10.4s, v28.8h\n smlal2 v31.8h, v29.16b, v30.16b\n " \
    "add v27.16b, v17.16b, v24.16b\n ldr d16, [%[y0], 0]\n add v30.16b, v19.16b, v24.16b\n add v29.16b, v18.16b, v25.16b\n " \
    "smull v28.8h, v26.8b, v27.8b\n ldr d17, [%[y0], 16]\n add %[y0], %[x1], %[at]\n sadalp v14.4s, v31.8h\n add %[w], %[w], 128\n " \
    "smull v31.8h, v29.8b, v30.8b\n smlal2 v31.8h, v29.16b, v30.16b\n add v30.16b, v23.16b, v24.16b\n ldr d19, [%[y0], 16]\n " \
    "smlal2 v28.8h, v26.16b, v27.16b\n ldr %[y2], [%[y0], 8]\n ldr %[y3], [%[y0], 24]\n add v26.16b, v20.16b, v25.16b\n " \
    "csel %[w], %[begin], %[w], eq\n add v29.16b, v22.16b, v25.16b\n ldr d18, [%[y0], 0]\n ins v16.d[1], %[half]\n add v27.16b, v21.16b, v24.16b\n " \
    "ldr d25, [%[w], 16]\n ldr %[half], [%[w], 24]\n sadalp v7.4s, v31.8h\n sadalp v3.4s, v28.8h\n ldr %[next], [%[w], 8]\n " \
    "smull v31.8h, v29.8b, v30.8b\n smlal2 v31.8h, v29.16b, v30.16b\n ins v25.d[1], %[half]\n smull v28.8h, v26.8b, v27.8b\n ldr d24, [%[w], 0]\n " \
    "smlal2 v28.8h, v26.16b, v27.16b\n sadalp v15.4s, v31.8h\n ins v17.d[1], %[y1]\n ins v19.d[1], %[y3]\n ins v18.d[1], %[y2]\n " \
    "sadalp v11.4s, v28.8h\n ins v24.d[1], %[next]\n b.ne 1b\n "
#define WHOLE_A53                                             /* 96 clocks in the model */ \
    "1:\n add %[half], %[at], 8\n ldr d16, [%[x0], %[at]]\n ldr d18, [%[x1], %[at]]\n ldr d20, [%[x2], %[at]]\n ldr d22, [%[x3], %[at]]\n " \
    "ldr d17, [%[x0], %[half]]\n ldr d19, [%[x1], %[half]]\n ldr d21, [%[x2], %[half]]\n ldr d23, [%[x3], %[half]]\n ldr d24, [%[w]]\n " \
    "ldr d25, [%[w], 8]\n .balign 16\n 2:\n smull v28.8h, v20.8b, v24.8b\n smull v27.8h, v18.8b, v24.8b\n ldr d30, [%[w], 32]\n " \
    "smlal v27.8h, v19.8b, v25.8b\n smlal v28.8h, v21.8b, v25.8b\n smull v29.8h, v22.8b, v24.8b\n smull v26.8h, v16.8b, v24.8b\n " \
    "smlal v29.8h, v23.8b, v25.8b\n ldr d31, [%[w], 40]\n add %[at], %[at], 16\n sadalp v8.4s, v28.8h\n smlal v26.8h, v17.8b, v25.8b\n " \
    "sadalp v4.4s, v27.8h\n sadalp v12.4s, v29.8h\n smull v27.8h, v18.8b, v30.8b\n sadalp v0.4s, v26.8h\n prfm pldl1keep, [%[w], 512]\n " \
    "smull v28.8h, v20.8b, v30.8b\n smlal v28.8h, v21.8b, v31.8b\n smull v29.8h, v22.8b, v30.8b\n smull v26.8h, v16.8b, v30.8b\n " \
    "smlal v26.8h, v17.8b, v31.8b\n smlal v29.8h, v23.8b, v31.8b\n ldr d24, [%[w], 64]\n smlal v27.8h, v19.8b, v31.8b\n sadalp v9.4s, v28.8h\n " \
    "smull v28.8h, v20.8b, v24.8b\n sadalp v13.4s, v29.8h\n smull v29.8h, v22.8b, v24.8b\n sadalp v1.4s, v26.8h\n ldr d25, [%[w], 72]\n " \
    "ldr d30, [%[w], 96]\n sadalp v5.4s, v27.8h\n smull v27.8h, v18.8b, v24.8b\n smlal v29.8h, v23.8b, v25.8b\n smull v26.8h, v16.8b, v24.8b\n " \
    "smlal v26.8h, v17.8b, v25.8b\n ldr d24, [%[w], 16]\n smlal v28.8h, v21.8b, v25.8b\n sadalp v14.4s, v29.8h\n smlal v27.8h, v19.8b, v25.8b\n " \
    "add %[half], %[at], 8\n sadalp v2.4s, v26.8h\n sadalp v10.4s, v28.8h\n ldr d25, [%[w], 24]\n ldr d31, [%[w], 104]\n " \
    "smull v26.8h, v16.8b, v30.8b\n smull v28.8h, v20.8b, v30.8b\n smull v29.8h, v22.8b, v30.8b\n smlal v26.8h, v17.8b, v31.8b\n " \
    "ldr d16, [%[x0], %[at]]\n ldr d20, [%[x2], %[at]]\n sadalp v6.4s, v27.8h\n ldr d22, [%[x3], %[at]]\n smlal v28.8h, v21.8b, v31.8b\n " \
    "smull v27.8h, v18.8b, v30.8b\n ldr d17, [%[x0], %[half]]\n ldr d30, [%[w], 48]\n smlal v27.8h, v19.8b, v31.8b\n ldr d18, [%[x1], %[at]]\n " \
    "smlal v29.8h, v23.8b, v31.8b\n sadalp v3.4s, v26.8h\n ldr d21, [%[x2], %[half]]\n ldr d19, [%[x1], %[half]]\n sadalp v11.4s, v28.8h\n " \
    "add %[at], %[at], 16\n sadalp v7.4s, v27.8h\n smull v27.8h, v18.8b, v24.8b\n smlal v27.8h, v19.8b, v25.8b\n sadalp v15.4s, v29.8h\n " \
    "smull v26.8h, v16.8b, v24.8b\n cmp %[at], %[wide]\n smlal v26.8h, v17.8b, v25.8b\n prfm pldl1keep, [%[w], 576]\n ldr d23, [%[x3], %[half]]\n " \
    "smull v28.8h, v20.8b, v24.8b\n smlal v28.8h, v21.8b, v25.8b\n sadalp v4.4s, v27.8h\n smull v29.8h, v22.8b, v24.8b\n " \
    "smlal v29.8h, v23.8b, v25.8b\n ldr d24, [%[w], 80]\n sadalp v8.4s, v28.8h\n csel %[at], xzr, %[at], eq\n ldr d31, [%[w], 56]\n " \
    "smull v27.8h, v18.8b, v30.8b\n smull v28.8h, v20.8b, v30.8b\n sadalp v0.4s, v26.8h\n smlal v27.8h, v19.8b, v31.8b\n sadalp v12.4s, v29.8h\n " \
    "smull v29.8h, v22.8b, v30.8b\n smlal v29.8h, v23.8b, v31.8b\n ldr d25, [%[w], 88]\n smull v26.8h, v16.8b, v30.8b\n " \
    "smlal v28.8h, v21.8b, v31.8b\n ldr d30, [%[w], 112]\n smlal v26.8h, v17.8b, v31.8b\n sadalp v5.4s, v27.8h\n smull v27.8h, v18.8b, v24.8b\n " \
    "add %[half], %[at], 8\n sadalp v13.4s, v29.8h\n ldr d31, [%[w], 120]\n smlal v27.8h, v19.8b, v25.8b\n sadalp v9.4s, v28.8h\n " \
    "add %[w], %[w], 128\n smull v28.8h, v20.8b, v24.8b\n smull v29.8h, v22.8b, v24.8b\n smlal v29.8h, v23.8b, v25.8b\n sadalp v6.4s, v27.8h\n " \
    "sadalp v1.4s, v26.8h\n smull v27.8h, v18.8b, v30.8b\n csel %[w], %[begin], %[w], eq\n smull v26.8h, v16.8b, v24.8b\n ldr d24, [%[w], 0]\n " \
    "smlal v28.8h, v21.8b, v25.8b\n sadalp v14.4s, v29.8h\n smlal v26.8h, v17.8b, v25.8b\n ldr d25, [%[w], 8]\n smlal v27.8h, v19.8b, v31.8b\n " \
    "smull v29.8h, v22.8b, v30.8b\n smlal v29.8h, v23.8b, v31.8b\n sadalp v10.4s, v28.8h\n smull v28.8h, v20.8b, v30.8b\n " \
    "ldr d23, [%[x3], %[half]]\n ldr d20, [%[x2], %[at]]\n sadalp v2.4s, v26.8h\n ldr d22, [%[x3], %[at]]\n smlal v28.8h, v21.8b, v31.8b\n " \
    "ldr d19, [%[x1], %[half]]\n smull v26.8h, v16.8b, v30.8b\n smlal v26.8h, v17.8b, v31.8b\n ldr d21, [%[x2], %[half]]\n " \
    "ldr d18, [%[x1], %[at]]\n sadalp v7.4s, v27.8h\n sadalp v15.4s, v29.8h\n ldr d17, [%[x0], %[half]]\n sadalp v11.4s, v28.8h\n " \
    "sadalp v3.4s, v26.8h\n ldr d16, [%[x0], %[at]]\n b.ne 2b\n "
#define DEEP_A53                                             /* 72 clocks in the model */ \
    ".balign 16\n 1:\n smull v14.8h, v20.8b, v26.8b\n smull v10.8h, v20.8b, v24.8b\n smull v15.8h, v22.8b, v26.8b\n smull v8.8h, v16.8b, v24.8b\n " \
    "smlal v15.8h, v23.8b, v27.8b\n smull v11.8h, v22.8b, v24.8b\n ldr d22, [%[y3], 16]\n smlal v14.8h, v21.8b, v27.8b\n " \
    "smlal v11.8h, v23.8b, v25.8b\n add %[at], %[at], 64\n smull v13.8h, v18.8b, v26.8b\n prfm pldl1keep, [%[w], 1152]\n " \
    "smull v12.8h, v16.8b, v26.8b\n smlal v10.8h, v21.8b, v25.8b\n ldr d20, [%[y2], 16]\n ldr d23, [%[y3], 24]\n smull v9.8h, v18.8b, v24.8b\n " \
    "ldr d16, [%[y0], 16]\n smlal v12.8h, v17.8b, v27.8b\n smlal v11.8h, v22.8b, v28.8b\n cmp %[at], %[most]\n prfm pldl1keep, [%[w], 1088]\n " \
    "smlal v9.8h, v19.8b, v25.8b\n ldr d18, [%[y1], 16]\n smlal v14.8h, v20.8b, v30.8b\n smlal v8.8h, v17.8b, v25.8b\n " \
    "smlal v15.8h, v22.8b, v30.8b\n ldr d26, [%[w], 160]\n ldr d25, [%[w], 136]\n smlal v13.8h, v19.8b, v27.8b\n smlal v9.8h, v18.8b, v28.8b\n " \
    "smlal v11.8h, v23.8b, v29.8b\n ldr d21, [%[y2], 24]\n smlal v8.8h, v16.8b, v28.8b\n ldr d22, [%[y3], 32]\n ldr d19, [%[y1], 24]\n " \
    "smlal v10.8h, v20.8b, v28.8b\n smlal v14.8h, v21.8b, v31.8b\n ldr d24, [%[w], 128]\n smlal v13.8h, v18.8b, v30.8b\n ldr d17, [%[y0], 24]\n " \
    "smlal v12.8h, v16.8b, v30.8b\n prfm pldl1keep, [%[w], 1216]\n ldr d16, [%[y0], 32]\n smlal v9.8h, v19.8b, v29.8b\n " \
    "smlal v15.8h, v23.8b, v31.8b\n ldr d23, [%[y3], 40]\n ldr d27, [%[w], 168]\n smlal v13.8h, v19.8b, v31.8b\n smlal v8.8h, v17.8b, v29.8b\n " \
    "ldr d19, [%[y1], 40]\n smlal v10.8h, v21.8b, v29.8b\n ldr d20, [%[y2], 32]\n csel %[at], xzr, %[at], eq\n smlal v12.8h, v17.8b, v31.8b\n " \
    "ldr d21, [%[y2], 40]\n smlal v11.8h, v22.8b, v24.8b\n ldr d18, [%[y1], 32]\n smlal v8.8h, v16.8b, v24.8b\n smlal v15.8h, v22.8b, v26.8b\n " \
    "ldr d31, [%[w], 184]\n smlal v12.8h, v16.8b, v26.8b\n ldr d29, [%[w], 152]\n smlal v11.8h, v23.8b, v25.8b\n ldr d30, [%[w], 176]\n " \
    "smlal v14.8h, v20.8b, v26.8b\n ldr d17, [%[y0], 40]\n ldr d22, [%[y3], 48]\n smlal v15.8h, v23.8b, v27.8b\n smlal v9.8h, v18.8b, v24.8b\n " \
    "ldr d28, [%[w], 144]\n smlal v10.8h, v20.8b, v24.8b\n ldr d20, [%[y2], 48]\n smlal v8.8h, v17.8b, v25.8b\n ldr d16, [%[y0], 48]\n " \
    "prfm pldl1keep, [%[w], 1024]\n smlal v12.8h, v17.8b, v27.8b\n ldr d17, [%[y0], 56]\n smlal v14.8h, v21.8b, v27.8b\n " \
    "smlal v15.8h, v22.8b, v30.8b\n ldr d23, [%[y3], 56]\n smlal v10.8h, v21.8b, v25.8b\n smlal v13.8h, v18.8b, v26.8b\n add %[y3], %[x3], %[at]\n " \
    "smlal v12.8h, v16.8b, v30.8b\n add %[y0], %[x0], %[at]\n smlal v9.8h, v19.8b, v25.8b\n ldr d21, [%[y2], 56]\n smlal v15.8h, v23.8b, v31.8b\n " \
    "add %[w], %[w], 256\n smlal v11.8h, v22.8b, v28.8b\n smlal v13.8h, v19.8b, v27.8b\n ldr d19, [%[y1], 56]\n ldr d18, [%[y1], 48]\n " \
    "smlal v14.8h, v20.8b, v30.8b\n add %[y2], %[x2], %[at]\n smlal v10.8h, v20.8b, v28.8b\n smlal v8.8h, v16.8b, v28.8b\n " \
    "add %[y1], %[x1], %[at]\n csel %[w], %[then], %[w], eq\n smlal v9.8h, v18.8b, v28.8b\n smlal v12.8h, v17.8b, v31.8b\n ldr d16, [%[y0], 0]\n " \
    "ldr d24, [%[w], 0]\n smlal v10.8h, v21.8b, v29.8b\n smlal v14.8h, v21.8b, v31.8b\n ldr d22, [%[y3], 0]\n smlal v11.8h, v23.8b, v29.8b\n " \
    "ldr d26, [%[w], 32]\n ldr d21, [%[y2], 8]\n smlal v13.8h, v18.8b, v30.8b\n ldr d30, [%[w], 48]\n smlal v9.8h, v19.8b, v29.8b\n " \
    "smlal v8.8h, v17.8b, v29.8b\n ldr d29, [%[w], 24]\n sadalp v2.4s, v10.8h\n ldr d28, [%[w], 16]\n smlal v13.8h, v19.8b, v31.8b\n " \
    "ldr d25, [%[w], 8]\n ldr d20, [%[y2], 0]\n sadalp v7.4s, v15.8h\n sadalp v1.4s, v9.8h\n ldr d27, [%[w], 40]\n ldr d18, [%[y1], 0]\n " \
    "sadalp v4.4s, v12.8h\n ldr d23, [%[y3], 8]\n sadalp v5.4s, v13.8h\n ldr d17, [%[y0], 8]\n sadalp v3.4s, v11.8h\n ldr d31, [%[w], 56]\n " \
    "sadalp v6.4s, v14.8h\n ldr d19, [%[y1], 8]\n sadalp v0.4s, v8.8h\n b.ne 1b\n "
