# Unit test coverage

Snapshot: 2026-12-11, revision `02986dd`. These results are from the
existing host tests, compiled on Windows with MSYS2 g++/gcov 16.2.0,
`-std=c++11 -O0 --coverage`. Both test executables passed.

| Production file | Executed lines | Branches taken at least once |
| --- | ---: | ---: |
| `cheesehead_timer/state_machine.cpp` | 36 / 73 (49.32%) | 18 / 35 (51.43%) |
| `cheesehead_timer/gyro.cpp` | 97 / 200 (48.50%) | 67 / 134 (50.00%) |

These are gcov's executable source lines and compiler-generated branches, not
percentages of all text lines or independent behavioral scenarios. The table
excludes fake headers, test code, standard libraries, and other application
files; it is **not** whole-project coverage. Other firmware files, including
the sketch, terminal, LEDs and button handling, were not instrumented.

## What the tests check

- State machine: flight throttle modifiers and clamping, BURP throttle,
  run-state and pitch-flag cutoffs, ramp-down, and a state timeout boundary.
- Lap counting: configured yaw axes, forward and reverse rotations, partial
  and reversing movement, the pre-limit BURP transition and lap-limit
  run-state shutdown.
- Gyro safety: excessive and low yaw, excessive pitch and pitch hysteresis,
  the flight yaw-check switch and the takeoff sample-count cutoff.

The lap-limit test checks `run_state`, not the fake servo output. The gyro
tests call the safety function directly using mocked angles; the state-machine
tests use fake Arduino and Servo interfaces. These tests do not establish
hardware, timing, sensor calibration, or integrated flight safety behavior.

## Notable gaps

- Gyro initialization and calibration, serial mock commands, gyro trim and
  maneuver boost are not executed by these suites.
- State-machine WAIT, ARMED, TAKEOFF_RAMP, TAKEOFF and RDYLAND output paths,
  and the automatic flight-speed increase, are not executed by these suites.
- The two suites are separate host executables; they do not exercise the
  complete sketch or actual sensor and actuator hardware together.

## Reproduce the measurement

From the repository root in PowerShell, with matching `g++` and `gcov`
installed and on `PATH`:

```powershell
$root = (Get-Location).Path
$out = Join-Path $env:TEMP ("new-timer-coverage-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $out | Out-Null
$app = Join-Path $root "cheesehead_timer"
$fake = Join-Path $root "tests\fakes"

foreach ($suite in @(@("state_machine", "state_machine_test"), @("gyro", "gyro_test"))) {
    $src = Join-Path $app ($suite[0] + ".cpp")
    $test = Join-Path $root ("tests\" + $suite[1] + ".cpp")
    $exe = Join-Path $out ($suite[0] + ".exe")
    & g++ -std=c++11 -O0 --coverage "-I$fake" "-I$app" $src $test -o $exe
    if ($LASTEXITCODE -ne 0) { throw "Coverage compilation failed" }
    & $exe
    if ($LASTEXITCODE -ne 0) { throw "Coverage test failed" }
}

Push-Location $out
try {
    foreach ($file in @("state_machine-state_machine.gcno", "gyro-gyro.gcno")) {
        & gcov -b -c $file
        if ($LASTEXITCODE -ne 0) { throw "gcov failed on $file" }
    }
}
finally {
    Pop-Location
}
Write-Host "Coverage files: $out"
```

Read each production file's `Lines executed` and `Taken at least once` entries
in the output. The generated `.gcov` files show per-line execution counts.
The directory is retained for inspection; delete it when no longer needed.
Compiler versions, build flags and code changes can change the results.
