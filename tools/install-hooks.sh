#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
git -C "$root" config --local core.hooksPath tools/hooks
echo "Installed tools/hooks/pre-push for this checkout."
