# Aplica s_fmal-ldexpl.patch a una copia de s_fmal.c (el host no tiene `patch`). Falla si el
# fuente no tiene exactamente la línea que el parche cambia: así no se aplica a ciegas.
import sys
src, dst = sys.argv[1], sys.argv[2]
old = "\treturn (ldexp(sum.hi, scale));\n"
new = "\treturn (ldexpl(sum.hi, scale));\n"
text = open(src).read()
if text.count(old) != 1:
    sys.exit("apply_fmal_fix: s_fmal.c no tiene una sola vez la línea del parche")
open(dst, "w").write(text.replace(old, new))
