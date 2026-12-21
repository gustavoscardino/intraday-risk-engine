"""Run with python evaluation/tools/test_paired_inference.py."""

import unittest
from statistics import mean, median, quantiles

from compare_feed_faults import session_counts, summarize
from paired_inference import SessionChanges, bootstrap_indices, compare, fit_statistic, panel, pooled_share


class PairedTests(unittest.TestCase):
    def test_circular_blocks_and_truncation(self):
        for idx in bootstrap_indices(7, 20, 5):
            self.assertEqual(len(idx), 7)
            for start in (0, 5):
                block = idx[start:start + 5]
                self.assertEqual(block, [(block[0] + i) % 7 for i in range(len(block))])

    def test_matched_draws_and_holm(self):
        x = [1, 20, 3, 40, 5]
        values = [x, x, [v + 1 for v in x], [v + 2 for v in x]]
        rows = compare("test", "test", "test", values,
                       lambda v, idx: mean(v[i] for i in idx), 1, draws=99)
        self.assertEqual(len(rows), 6)
        self.assertEqual(rows[0]["p_holm"], 1)
        self.assertEqual(rows[0]["p_value"], 1)
        self.assertEqual([r["difference"] for r in rows], [0, -1, -2, -1, -2, -1])
        for r in rows[1:]:
            self.assertEqual(r["p_value"], .01)
            self.assertEqual(r["p_holm"], .06)

    def test_missing_pair_fails(self):
        with self.assertRaises(ValueError):
            panel([{"day": 1, "model": "EWMA-N", "x": 1}], "day", lambda r: r["x"])

    def test_pooled_rates_and_daily_medians(self):
        self.assertEqual(pooled_share([(1, 1), (1, 9)], [0, 1]), 20)
        self.assertEqual(fit_statistic([[1, 3, 5], [5, 2, 6], [8, 1, 4]], [0, 1, 2]), 5)

    def test_pooled_changes(self):
        days = [[0, 0, 2], [3], [2, 4, 5, 30], []]
        changes = SessionChanges(days)
        for idx in ([0, 1, 2, 3], [1, 1, 0], [2, 0, 2], [3, 2]):
            values = [x for i in idx for x in days[i]]
            self.assertEqual(changes.percentile(idx, 50), median(values))
            self.assertAlmostEqual(changes.percentile(idx, 95),
                                   quantiles(values, n=20, method="inclusive")[-1])

    def test_changed_pairs_only(self):
        clean = {i: (x, 0, 0) for i, x in enumerate([0, 100, 100, -100, 100])}
        faulty = {i: (x, 0, 0) for i, x in enumerate([10, 100, 106, -98])}
        row = summarize("test", "delay", "model", clean, faulty, {})
        self.assertEqual((row["comparable"], row["changed"]), (3, 2))
        self.assertAlmostEqual(row["frequency_pct"], 200 / 3)
        self.assertEqual(row["conditional_median_pct"], 4)
        self.assertAlmostEqual(row["conditional_p95_pct"], 5.8)
        self.assertEqual(row["withheld_pct"], 20)

    def test_both_directions_of_unpaired_issuance(self):
        keys = [(str(i), "86400", "87300") for i in range(5)]
        clean = dict(zip(keys, [(100,), (100,), (0,), (10,)]))
        faulty = dict(zip(keys, [(106,), (100,), (3,)]))
        faulty[keys[4]] = (20,)
        row, = session_counts("test", "combined", "model", clean, faulty, keys)
        self.assertEqual(row["eligible"], 2)
        self.assertEqual(row["changed"], 1)
        self.assertEqual(row["changes_pct"], "6.0")
        self.assertEqual((row["withheld"], row["reference"]), (1, 4))


if __name__ == "__main__":
    unittest.main()
