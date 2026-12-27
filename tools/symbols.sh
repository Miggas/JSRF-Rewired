#!/bin/bash
# tools/symbols.sh -- the Linux build's addresses by name: function, file and line.
# usage: tools/symbols.sh <jsrf_port> <address in hex>...    (a crash's, from jsrf_port.log)
exec addr2line -Cfpe "$1" "${@:2}"
