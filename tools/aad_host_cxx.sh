#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# NBT-AAD's own host tests (make test-upstream): the host compiler with the fork's seams header first, as every
# NBT-AAD source is built here (AAD_SEAMS in the Makefile). One program, since some of its tests run $CXX themselves.
exec "${AAD_HOST_CXX:-g++}" -include "${AAD_SEAMS_HEADER:?}" "$@"
