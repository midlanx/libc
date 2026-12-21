# Doc 31: resume las líneas de contadores de alloc_bench (just _alloc-contadores). Cada línea de entrada:
#   <nombre> <corrida> <escenario>: ciclos X instr X l1d_acc X l1d_miss X l2_miss X br_miss X dtlb_miss X ipc X
# Por escenario del allocator `n`: ciclos mínimo y mediana; lo demás, la mediana de las corridas.
$1 == n && $3 != "carga" {
    k = $3; sub(":", "", k)
    if (!(k in nk)) { orden[++no] = k }
    m = ++nk[k]
    cyc[k, m] = $5; ins[k, m] = $7; l1a[k, m] = $9; l1m[k, m] = $11; l2m[k, m] = $13; brm[k, m] = $15; tlb[k, m] = $17
}
function med(a, k, m,   i, j, t, v) {
    for (i = 1; i <= m; i++) v[i] = a[k, i] + 0
    for (i = 1; i <= m; i++) for (j = i + 1; j <= m; j++) if (v[j] < v[i]) { t = v[i]; v[i] = v[j]; v[j] = t }
    return v[int((m + 1) / 2)]
}
function mn(a, k, m,   i, x) {
    x = a[k, 1] + 0
    for (i = 2; i <= m; i++) if (a[k, i] + 0 < x) x = a[k, i] + 0
    return x
}
END {
    for (o = 1; o <= no; o++) {
        k = orden[o]; m = nk[k]
        printf "CONTADORES %s: ciclos min %.1f med %.1f · instr %.1f · l1d_acc %.1f · l1d_miss %.2f · l2_miss %.2f · br_miss %.2f · dtlb_miss %.3f (%d corridas)\n", \
            k, mn(cyc, k, m), med(cyc, k, m), med(ins, k, m), med(l1a, k, m), med(l1m, k, m), med(l2m, k, m), med(brm, k, m), med(tlb, k, m), m
    }
}
