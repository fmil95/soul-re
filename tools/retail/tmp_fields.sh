#!/bin/sh
# tmp_fields.sh <unit>...: compile <unit>-JLY14.c for retail with the prototype-only Instance fields
# appended at the end of the struct (real offsets unchanged), so fd.sh can diff the other functions.
set -e
cp include/Game/TYPES.h build_retail/TYPES.h.bak
trap 'cp build_retail/TYPES.h.bak include/Game/TYPES.h' EXIT
python3 - <<'PY'
p='include/Game/TYPES.h'; s=open(p).read()
old="    CVECTOR *perVertexColor;\n} Instance;"
new="""    CVECTOR *perVertexColor;
#ifdef VERSION_RETAIL
    void *dsignal; void *shadow0; void *shadow1; void *extraLight; Position extraLightDir; short extraLightScale;
    void *additionalDrawFunc; long currentSubState; long work6; long work7; long work8; long work9;
#endif
} Instance;"""
assert old in s; open(p,'w').write(s.replace(old,new,1))
PY
for u in "$@"; do rm -f build_retail/src/$u-JLY14.c.o; make VERSION=RETAIL build_retail/src/$u-JLY14.c.o >/dev/null; done
