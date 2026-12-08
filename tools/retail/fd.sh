#!/bin/sh
# fd.sh <unit> <func>: diff the prototype C (compiled for retail) against retail for one function
python3 tools/retail/func_diff.py build_retail/src/$1-JLY14.c.o build_retail/retail/asm/$1.s.o $2
