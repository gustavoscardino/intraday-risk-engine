# Five-second replay experiment

This earlier experiment used five-second prices, a five-minute horizon and forecasts every minute. Its EWMA and GARCH filters use five offset timelines so the targets scored within each timeline do not overlap. It retains its own input handling, CLI and scenario tests and reuses the model code from the single-stock replay.

Run `bash archive/high_frequency/run.sh` from the repository root. Pass `--prices FILE` for a two-column `timestamp,price` CSV, or omit it to use the seeded simulation. `run.bat` is the Windows equivalent. Build all targets and run `ctest --test-dir archive/high_frequency/build -R high_frequency` to check the original feature-window and output contracts.
