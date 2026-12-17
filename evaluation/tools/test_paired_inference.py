"""Run with python evaluation/tools/test_paired_inference.py."""

import unittest
from statistics import mean

from compare_all import bootstrap_indices
from compare_feed_faults import session_counts
from paired_inference import compare, fit_statistic, panel, pooled_share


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
        for r in rows[1:]:
            self.assertAlmostEqual(r["lower"], r["difference"])
            self.assertAlmostEqual(r["upper"], r["difference"])
            self.assertEqual(r["p_holm"], .06)

    def test_missing_pair_fails(self):
        with self.assertRaises(ValueError):
            panel([{"day": 1, "model": "EWMA-N", "x": 1}], "day", lambda r: r["x"])

    def test_pooled_rates_and_daily_medians(self):
        self.assertEqual(pooled_share([(1, 1), (1, 9)], [0, 1]), 20)
        self.assertEqual(fit_statistic([[1, 3, 5], [5, 2, 6], [8, 1, 4]], [0, 1, 2]), 5)

    def test_both_directions_of_unpaired_issuance(self):
        keys = [(str(i), "86400", "87300") for i in range(5)]
        clean = dict(zip(keys, [(100,), (100,), (0,), (10,)]))
        faulty = dict(zip(keys, [(106,), (100,), (3,)]))
        faulty[keys[4]] = (20,)
        for scenario, expected in (("faulty_feed", (3, 4)), ("combined", (1, 2))):
            row, = session_counts("test", scenario, "model", clean, faulty, keys)
            self.assertEqual((row["affected"], row["eligible"]), expected)
            self.assertEqual((row["withheld"], row["reference"]), (1, 4))


if __name__ == "__main__":
    unittest.main()
