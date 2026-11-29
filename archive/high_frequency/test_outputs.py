"""Regression check for the archived five-second replay."""
import csv
import math
import random
import subprocess
import sys
import tempfile
from collections import defaultdict
from pathlib import Path
from statistics import NormalDist


MODELS = {"Realized-CAViaR", "EWMA-N", "GARCH-t", "EWMA-t"}


def rows(path):
    with open(path, newline='') as file:
        result = list(csv.DictReader(file))
    assert all(None not in row for row in result), f'malformed CSV: {path}'
    return result


def high_frequency(exe, root):
    rng = random.Random(17)
    prices, price = [], 100.
    for i in range(20001):
        if i:
            price *= math.exp(rng.gauss(0, .00015))
        prices.append((200+i*5, price))  # nonzero minute phase, crossing midnight
    path = root / 'five_seconds.csv'
    with open(path, 'w', newline='') as file:
        writer = csv.writer(file)
        writer.writerow(['timestamp', 'price'])
        writer.writerows(prices)
    out = root / 'hf'
    subprocess.run([str(exe), '--prices', str(path), '--out', str(out)], check=True, capture_output=True)
    forecasts = rows(out / 'forecasts.csv')
    assert {r['model'] for r in forecasts} == MODELS
    parameters = rows(out / 'params_daily.csv')
    assert len(parameters) == 16  # CAViaR + 5 EWMA-N + 5 GARCH-t + 5 EWMA-t phases
    variances = {int(r['phase']): float(r['ewma_variance']) for r in parameters if r['model'] == 'EWMA-N'}
    lambdas = {int(r['phase']): float(r['lambda']) for r in parameters if r['model'] == 'EWMA-N'}
    assert all(.8 <= lam <= .999 for lam in lambdas.values())  # estimated per phase
    cutoff = prices[len(prices)//2][0]
    ewma_n, t_quantiles = {}, {}
    tail = NormalDist().inv_cdf(1-.99)
    selected = []
    for row in forecasts:
        time = int(row['forecast_time'])
        i = (time-200)//5
        assert int(row['target_time']) == time+300
        if row['model'] == 'Realized-CAViaR':
            expected = math.log(prices[i][1])-math.log(prices[i-60][1])
            assert math.isclose(float(row['aggregate_return']), expected, abs_tol=1e-13)
            if i+60 < len(prices):
                expected = math.log(prices[i+60][1])-math.log(prices[i][1])
                assert math.isclose(float(row['target_return']), expected, abs_tol=1e-13)
            else:
                assert math.isnan(float(row['target_return']))
                assert row['exception'] == '' and row['evaluated'] == '0'
            if row['evaluated'] == '1':
                selected.append((time, time+300))
        if row['model'] == 'EWMA-N':
            phase = (time-200)//60 % 5
            if time > cutoff:
                r = float(row['aggregate_return'])
                variances[phase] = lambdas[phase]*variances[phase]+(1-lambdas[phase])*r*r
            expected = tail * math.sqrt(variances[phase])
            assert math.isclose(float(row['quantile']), expected, rel_tol=1e-12)
            ewma_n[time] = float(row['quantile'])
        if row['model'] == 'EWMA-t':
            t_quantiles[time] = float(row['quantile'])
    assert all(a[1] <= b[0] for a, b in zip(selected, selected[1:]))
    # EWMA-t uses EWMA-N's sigma: per phase the ratio of the two quantiles is the ratio of the tails.
    nus = {int(r['phase']): float(r['nu']) for r in parameters if r['model'] == 'EWMA-t'}
    assert all(2.5 <= nu <= 60 for nu in nus.values())
    ratios = defaultdict(set)
    for time, q in t_quantiles.items():
        ratios[(time-200)//60 % 5].add(round(q / ewma_n[time], 9))
    assert all(len(r) == 1 and next(iter(r)) >= 1 for r in ratios.values())
    assert len(rows(out / 'risk_5m.csv')) == len(forecasts)
    for model in ('Realized-CAViaR', 'EWMA-N', 'GARCH-t'):
        assert [(r['forecast_time'], r['evaluated']) for r in forecasts if r['model'] == model] == [
            (r['forecast_time'], r['evaluated']) for r in forecasts if r['model'] == 'Realized-CAViaR']
    # Explicit session gap resets features and prevents future labels crossing it.
    with open(path, 'w', newline='') as file:
        writer = csv.writer(file)
        writer.writerow(['timestamp', 'price'])
        writer.writerows((t+(86400 if i>=10000 else 0), p) for i, (t, p) in enumerate(prices))
    rejected = subprocess.run([str(exe), '--prices', str(path), '--out', str(root/'rejected')], capture_output=True)
    assert rejected.returncode != 0
    subprocess.run([str(exe), '--prices', str(path), '--reset-on-gap', '--refit', 'daily', '--out', str(root/'reset')], check=True, capture_output=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="high-frequency-replay-") as directory:
        high_frequency(Path(sys.argv[1]).resolve(), Path(directory))
