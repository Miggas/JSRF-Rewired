#!/bin/bash
# tools/symbols.sh -- the Linux build's addresses by name: function, file and line.
# usage: tools/symbols.sh <jsrf_rewired> <address in hex>...    (a crash's, from jsrf_rewired.log)
exec addr2line -Cfpe "$1" "${@:2}"
