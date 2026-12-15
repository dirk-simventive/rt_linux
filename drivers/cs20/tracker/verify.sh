#!/usr/bin/env bash
set -euo pipefail
export CS20_TAKE="$(realpath "${1:?Pass a recording directory}")"
cd "$(dirname "$0")/../../.."
dir=.local/cs20/tracker
"$dir/cs20_tracker" --replay "$CS20_TAKE" --csv > "$dir/native.csv"
matlab -batch "addpath('drivers/cs20/tracker'); referenceReplay(getenv('CS20_TAKE'),'$dir/reference.csv')"
python3 - "$dir" <<'PY'
import sys
import numpy as np
from pathlib import Path

native, reference = (np.loadtxt(Path(sys.argv[1])/f"{name}.csv", delimiter=",", ndmin=2)
                     for name in ("native", "reference"))
np.testing.assert_equal(native[:, [0,1,2,3,4,6]], reference[:, [0,1,2,3,4,6]])
np.testing.assert_allclose(native, reference, rtol=0, atol=1e-6, equal_nan=True)
print(f"{len(native)} frames matched, max difference {np.nanmax(abs(native-reference)):.3g}")
PY
