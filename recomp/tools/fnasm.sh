#!/bin/sh
# usage: fnasm.sh <ADDR hex upper, e.g. 82281308>  -- prints the PPC listing of one recompiled function
cd "$(dirname "$0")/../ppc"
f=$(grep -l "^PPC_FUNC_IMPL(__imp__sub_$1)" ppc_recomp.*.cpp)
awk -v n="PPC_FUNC_IMPL(__imp__sub_$1) {" '$0==n{p=1;next} p&&/^PPC_/{exit} p&&/^loc_/{print} p&&/^\t\/\/ /{sub(/^\t\/\/ /,"\t");print}' $f
