#!/usr/bin/env bash
# Installers and updaters of 1.x and later run this from a release archive; gasp.sh does the work.
exec bash "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")/gasp.sh" "${@:-install}"
