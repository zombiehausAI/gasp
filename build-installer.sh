#!/usr/bin/env bash
# Kept for CI and habit: tests, builds and packages the release archive into dist/.
exec "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")/gasp.sh" package
