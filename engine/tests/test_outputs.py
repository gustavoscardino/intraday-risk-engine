"""Independent CSV/backtest oracle and executable-level integration tests (stdlib only)."""

import csv
import math
import random
import subprocess
import sys
import tempfile
from collections import defaultdict
from datetime import datetime, timedelta, timezone
from pathlib import Path


def rows(path):
    with open(path, newline="") as file:
        result = list(csv.DictReader(file))
    assert all(None not in row for row in result), f"malformed CSV: {path}"
    return result


def run(exe, dataset, out, *args):
    subprocess.run(
        [
            str(exe),
            "--data",
            str(dataset),
            "--ticker",
            "TEST",
            "--window-days",
            "5",
            "--out",
            str(out),
            *args,
        ],
        check=True,
        capture_output=True,
        text=True,
    )
    return rows(out / "forecasts.csv")


def fixture(folder):
    folder.mkdir()
    (folder / "assets.csv").write_text("ticker\nTEST\n")
    rng = random.Random(921)
    history = {}
    with open(folder / "prices_15m.csv", "w", newline="") as file:
        writer = csv.writer(file)
        writer.writerow(["timestamp", "ticker", "open", "high", "low", "close", "volume"])
        for day in range(9):
            price = 100.0
            for slot in range(28):
                time = datetime(2026, 10, 5, 10, 15, tzinfo=timezone.utc) + timedelta(
                    days=day, minutes=15 * slot
                )
                r = rng.gauss(0, 0.002 * (1 + day / 9))
                close = price * math.exp(r)
                writer.writerow(
                    [
                        time.strftime("%Y-%m-%d %H:%M:%S"),
                        "TEST",
                        price,
                        max(price, close),
                        min(price, close),
                        close,
                        1000,
                    ]
                )
                history[int(time.timestamp())] = r
                price = close
    return history


MODELS = {"Realized-CAViaR", "EWMA-N", "GARCH-t", "EWMA-t"}


def verify_output(out, exposure, confidence, models=MODELS):
    forecasts = rows(out / "forecasts.csv")
    groups = defaultdict(list)
    for row in forecasts:
        groups[row["model"]].append(row)
        q, target = float(row["quantile"]), float(row["target_return"])
        assert math.isclose(float(row["var"]), -exposure * math.expm1(q), rel_tol=1e-12)
        assert math.isclose(
            float(row["realized_pnl"]), exposure * math.expm1(target), rel_tol=1e-12, abs_tol=1e-12
        )
    assert set(groups) == models
    target_sets = [
        {r["target_time"] for r in group if r["evaluated"] == "1"} for group in groups.values()
    ]
    assert all(t == target_sets[0] for t in target_sets)
    assert len(target_sets[0]) == 4 * 28
    for summary in rows(out / "backtest_summary.csv"):
        group = [r for r in groups[summary["model"]] if r["evaluated"] == "1"]
        sign = -1 if exposure < 0 else 1
        errors = [sign * (float(r["target_return"]) - float(r["quantile"])) for r in group]
        hits = sum(error < 0 for error in errors)
        assert hits == int(summary["exceptions"])
        assert int(summary["n"]) == len(group)
        expected = sum(error * (1 - confidence - (error < 0)) for error in errors) / len(group)
        assert math.isclose(float(summary["mean_pinball"]), expected, rel_tol=1e-12)
        assert math.isclose(float(summary["rate"]), hits / len(group), abs_tol=1e-15)
    for row in rows(out / "benchmark.csv"):
        assert set(row) == {"model", "mean_ns", "p50_ns", "p95_ns", "p99_ns",
                            "updates_per_second", "timed_updates", "batch_size"}
        assert 0 <= float(row["p50_ns"]) <= float(row["p95_ns"]) <= float(row["p99_ns"])
        assert int(row["timed_updates"]) >= int(row["batch_size"]) > 0
    # The hourly breakdown partitions exactly the evaluated targets of each model.
    hourly = defaultdict(lambda: [0, 0])
    for row in rows(out / "backtest_by_hour.csv"):
        hourly[row["model"]][0] += int(row["n"])
        hourly[row["model"]][1] += int(row["exceptions"])
    for summary in rows(out / "backtest_summary.csv"):
        assert hourly[summary["model"]] == [int(summary["n"]), int(summary["exceptions"])]
    assert len(rows(out / "risk_15m.csv")) == len(forecasts)
    return forecasts


def verify_fit(out, history, confidence):
    """Reconstruct features and recursive training objective independently of C++."""
    times = sorted(history)
    forecasts = {int(r["forecast_time"]): r for r in rows(out / "forecasts.csv")
                 if r["model"] == "Realized-CAViaR"}
    for row in rows(out / "params_daily.csv"):
        if row["model"] != "Realized-CAViaR":
            continue
        start, end, effective = map(
            int, (row["training_start"], row["training_end"], row["effective_time"])
        )
        magnitudes = [abs(history[t]) for t in times if start <= t <= end]
        cap = sorted(magnitudes)[int(0.995 * len(magnitudes))]
        factors = [sum(min(x, cap) for x in magnitudes[k::28]) / len(magnitudes[k::28]) for k in range(28)]
        rms = math.sqrt(sum(x * x for x in factors) / 28)
        factors = [x / rms for x in factors] if (out / "diurnal_profile.csv").exists() else [1.0] * 28
        adjusted = [history[t] / factors[i % 28] for i, t in enumerate(times)]
        features = []
        for i in range(4, len(times)):
            past = adjusted[i - 4 : i]
            features.append((times[i] - 900, times[i], sum(past), sum(r * r for r in past), adjusted[i]))
        train = [f for f in features if start <= f[0] < effective]
        targets = sorted(f[4] for f in train if f[1] <= end)
        tau = 1 - confidence
        initial = targets[math.floor(tau * (len(targets) - 1))]
        assert math.isclose(float(row["initial_quantile"]), initial, abs_tol=1e-14)
        beta = [float(row[f"beta{i}"]) for i in range(4)]
        q, loss, constant = initial, 0.0, 0.0
        for _, target_time, aggregate, rv, target in train:
            q = beta[0] + beta[1] * q + beta[2] * abs(aggregate) + beta[3] * math.sqrt(rv)
            if target_time <= end:
                error = target - q
                loss += error * (tau - (error < 0))
                error = target - initial
                constant += error * (tau - (error < 0))
        loss /= len(targets)
        constant /= len(targets)
        assert math.isclose(float(row["mean_pinball"]), loss, abs_tol=1e-13)
        assert math.isclose(float(row["last_quantile"]), q, abs_tol=1e-13)
        assert math.isclose(float(row["constant_pinball"]), constant, abs_tol=1e-13)
        assert loss <= constant + 1e-13
        for issue, target, aggregate, rv, _ in features:
            if effective <= issue < effective + 86400:
                forecast = forecasts[issue]
                assert math.isclose(float(forecast["aggregate_return"]), aggregate, abs_tol=1e-13)
                assert math.isclose(float(forecast["realized_variance"]), rv, abs_tol=1e-13)
                q = beta[0] + beta[1] * q + beta[2] * abs(aggregate) + beta[3] * math.sqrt(rv)
                expected = q * factors[times.index(target) % 28]
                assert math.isclose(float(forecast["quantile"]), expected, abs_tol=1e-13)


def verify_arrivals(exe, data, root, daily):
    original = rows(data / "prices_15m.csv")
    start = 5 * 28 + 6
    # The later close arrives first. Also exercise a delay through the last
    # forecast of the day, before the next daily fit.
    arrivals = {start: start + 4, start + 1: start + 2, start + 20: start + 21}

    def replay(name, records, refit="daily"):
        path = root / (name + ".csv")
        with path.open("w", newline="") as file:
            writer = csv.DictWriter(file, fieldnames=records[0].keys())
            writer.writeheader()
            writer.writerows(records)
        return run(exe, data, root / name, "--prices", str(path), "--refit", refit)

    def predictions(records):
        result = defaultdict(dict)
        for r in records:
            result[int(r["forecast_time"])][r["model"]] = r["quantile"]
        return result

    def issue(i):
        stamp = datetime.fromisoformat(original[i]["timestamp"])
        return int(stamp.replace(tzinfo=timezone.utc).timestamp())

    late = [dict(r, arrival_timestamp=original[arrivals.get(i, i)]["timestamp"])
            for i, r in enumerate(original)]
    actual = predictions(replay("late", late[::-1]))
    clean = predictions(daily)
    assert actual.keys() == clean.keys()
    expected = dict(clean)
    for name, absent, slots in [
        ("first", {start}, [0, 2, 3]),
        ("both", {start, start + 1}, [1]),
        ("last", {start + 20}, [20]),
    ]:
        masked = [r for i, r in enumerate(original) if i not in absent]
        oracle = predictions(replay(name, masked))
        for slot in slots:
            t = issue(start + slot)
            expected[t] = oracle[t]
    assert actual == expected  # including recovery at receipt and next day's refit
    assert set(actual[issue(start)]) == MODELS - {"Realized-CAViaR"}
    assert actual[issue(start + 2)] != clean[issue(start + 2)]
    assert actual[issue(start + 4)] == clean[issue(start + 4)]

    # A future extreme print must not enter the cross-stock filter early.
    shock = [dict(r) for r in late]
    shock[start]["close"] = "170"
    changed = predictions(replay("late_shock", shock))
    for t in actual:
        if t < issue(start + 4):
            assert changed[t] == actual[t]
    # A duplicate with an earlier receipt wins even if placed last in the file.
    duplicate = [*late, dict(late[start], arrival_timestamp=original[start]["timestamp"])]
    assert predictions(replay("early_copy", duplicate))[issue(start)] == clean[issue(start)]
    for receipt in (start - 1, start + 28):
        invalid = list(late)
        invalid[start] = dict(late[start], arrival_timestamp=original[receipt]["timestamp"])
        try:
            replay("invalid_receipt", invalid)
        except subprocess.CalledProcessError as error:
            assert "arrival must" in error.stderr
        else:
            raise AssertionError("accepted an invalid receipt time")


def verify_market_arrival(exe, root):
    # Three simultaneous jumps clear the market-wide threshold. Until the
    # third arrives, the first two must be treated as isolated moves.
    data = root / "market"
    fixture(data)
    stocks = ["TEST", "SECOND", "THIRD"]
    (data / "assets.csv").write_text("ticker\n" + "\n".join(stocks) + "\n")
    prices = rows(data / "prices_15m.csv")
    jump = 5 * 28 + 7
    issue = int(datetime.fromisoformat(prices[jump]["timestamp"]).replace(tzinfo=timezone.utc).timestamp())
    records = []
    for i, r in enumerate(prices):
        for stock in stocks:
            record = dict(r, ticker=stock, arrival_timestamp=r["timestamp"])
            if i == jump:
                record["close"] = str(float(record["close"]) * 0.85)
            records.append(record)

    def replay(name):
        with (data / "prices_15m.csv").open("w", newline="") as file:
            writer = csv.DictWriter(file, fieldnames=records[0].keys())
            writer.writeheader()
            writer.writerows(records)
        return {(int(r["forecast_time"]), r["model"]): r["var"]
                for r in run(exe, data, root / name, "--refit", "daily")}

    clean = replay("market_complete")
    records[jump * 3 + 2]["arrival_timestamp"] = prices[jump + 1]["timestamp"]
    late = replay("market_late")
    assert (issue, "Realized-CAViaR") in clean and (issue, "Realized-CAViaR") not in late
    assert float(late[issue, "EWMA-N"]) < float(clean[issue, "EWMA-N"])
    assert {k: v for k, v in late.items() if k[0] != issue} == {
        k: v for k, v in clean.items() if k[0] != issue
    }


def main():
    exe = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="rcaviar-contract-") as directory:
        root = Path(directory)
        data = root / "data"
        history = fixture(data)
        run(exe, data, root / "daily", "--refit", "daily")
        daily = verify_output(root / "daily", 100000, 0.99)
        verify_fit(root / "daily", history, 0.99)
        verify_arrivals(exe, data, root, daily)
        verify_market_arrival(exe, root)
        reordered = run(exe, data, root / "reordered", "--refit", "daily", "--benchmark-order", "3210")
        assert reordered == daily
        assert {r["model"] for r in rows(root / "reordered" / "benchmark.csv")} == MODELS
        opening = daily[0]
        assert int(opening["forecast_time"]) % 86400 == 10 * 3600
        # A missing input bar stops CAViaR at its close, while the variance models continue.
        prices = root / "drop.csv"
        missing = int(opening["target_time"]) + 900
        with prices.open("w", newline="") as file:
            price_rows = rows(data / "prices_15m.csv")
            out = csv.DictWriter(file, fieldnames=price_rows[0].keys())
            out.writeheader()
            out.writerows(
                row
                for row in price_rows
                if int(datetime.fromisoformat(row["timestamp"]).replace(tzinfo=timezone.utc).timestamp())
                != missing
            )
        degraded = run(exe, data, root / "missing", "--prices", str(prices), "--refit", "once")
        emitted = {r["model"] for r in degraded if int(r["forecast_time"]) == missing}
        assert emitted == MODELS - {"Realized-CAViaR"}
        assert len(rows(root / "missing" / "availability.csv")) == 4 * 28 * len(MODELS)

        # After the next close the two-bar return bridges the gap. The first bar
        # of the day and the last bar of the previous session retain their own scales.
        factors = [float(r["factor"]) for r in rows(root / "missing" / "diurnal_profile.csv")]
        merged = next(r for r in degraded if r["model"] == "Realized-CAViaR"
                      and int(r["forecast_time"]) == missing + 900)
        start = int(opening["target_time"])
        prior_close = max(t for t in history if t < start)
        scale = math.sqrt((factors[1] ** 2 + factors[2] ** 2) / 2)
        parts = [history[prior_close] / factors[-1], history[start] / factors[0],
                 (history[missing] + history[missing + 900]) / scale]
        assert math.isclose(float(merged["aggregate_return"]), sum(parts), abs_tol=1e-13)
        assert math.isclose(float(merged["realized_variance"]), sum(x * x for x in parts), abs_tol=1e-13)

        params = rows(root / "daily" / "params_daily.csv")
        calendars = defaultdict(list)
        for row in params:
            assert int(row["training_end"]) < int(row["effective_time"])
            calendars[row["model"]].append(
                (row["effective_time"], row["training_start"], row["training_end"])
            )
        assert len(calendars["Realized-CAViaR"]) == 4
        assert (
            calendars["Realized-CAViaR"]
            == calendars["EWMA-N"]
            == calendars["GARCH-t"]
            == calendars["EWMA-t"]
        )
        assert len({r[1] for r in calendars["Realized-CAViaR"]}) == 4
        assert len(rows(root / "daily" / "diurnal_profile.csv")) == 28
        run(exe, data, root / "once", "--refit", "once")
        assert len(rows(root / "once" / "params_daily.csv")) == 4
        run(exe, data, root / "raw", "--refit", "daily", "--diurnal", "off")
        verify_fit(root / "raw", history, 0.99)
        # RiskMetrics reference: fixed lambda .94, raw returns -> named EWMA-N (ref).
        run(exe, data, root / "reference", "--refit", "once", "--diurnal", "off", "--lambda", ".94")
        verify_output(
            root / "reference", 100000, 0.99, {"Realized-CAViaR", "EWMA-N (ref)", "GARCH-t", "EWMA-t"}
        )
        assert not (root / "reference" / "diurnal_profile.csv").exists()
        assert {
            float(r["lambda"])
            for r in rows(root / "reference" / "params_daily.csv")
            if r["model"] == "EWMA-N (ref)"
        } == {0.94}
        run(exe, data, root / "short", "--refit", "once", "--exposure", "-200000", "--confidence", ".95")
        verify_output(root / "short", -200000, 0.95)
        # Changing strictly future data cannot change the first prediction or calibration.
        first_time = int(daily[0]["forecast_time"])
        price_rows = rows(data / "prices_15m.csv")
        for row in price_rows:
            time = int(
                datetime.strptime(row["timestamp"], "%Y-%m-%d %H:%M:%S")
                .replace(tzinfo=timezone.utc)
                .timestamp()
            )
            if time > first_time:
                row["close"] = str(float(row["close"]) * 1.0001)
        with open(data / "prices_15m.csv", "w", newline="") as file:
            writer = csv.DictWriter(file, fieldnames=price_rows[0].keys())
            writer.writeheader()
            writer.writerows(price_rows)
        changed = run(exe, data, root / "changed", "--refit", "daily")
        for before, after in zip(daily[:4], changed[:4]):
            assert before["model"] == after["model"]
            assert before["quantile"] == after["quantile"]
        for args in [
            ("--confidence", "1"),
            ("--lambda", "0"),
            ("--refit", "weekly"),
            ("--diurnal", "maybe"),
            ("--exposure", "nan"),
            ("--window-days", "4x"),
            ("--benchmark-order", "1102"),
            ("--unknown", "1"),
        ]:
            proc = subprocess.run(
                [str(exe), "--data", str(data), "--ticker", "TEST", *args], capture_output=True
            )
            assert proc.returncode != 0, args
    print(
        "CSV contract, independent pinball/fit oracle, daily rolling schedule, shorts and causality passed"
    )


if __name__ == "__main__":
    main()
