# Activates the repo-local ESP-IDF environment (idf.py, toolchains) in the
# current shell. Must be *sourced*, not executed:
#
#   . ./tools/env.sh
_jgc_root="$(cd "$(dirname "${BASH_SOURCE[0]:-$0}")/.." && pwd)"
export IDF_TOOLS_PATH="$_jgc_root/.espressif"
. "$_jgc_root/sdk/esp-idf/export.sh"
unset _jgc_root
