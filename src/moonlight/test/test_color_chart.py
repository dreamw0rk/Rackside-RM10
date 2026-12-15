import unittest
import color_chart as chart


class TestColorChart(unittest.TestCase):
    def test_levels_and_matrix(self):
        self.assertEqual(chart.html().count('style="background:rgb('), 24)
        for standard in ("BT.601", "BT.709"):
            for full in (True, False):
                patches = chart.expected(standard, full)
                self.assertEqual((patches[0], patches[3]), (0, 255) if full else (16, 235))
                noisy = [max(0, min(255, v + (i % 5 - 2))) for i, v in enumerate(patches)]
                result = chart.identify(noisy)
                self.assertEqual(result["matrix"], standard)
                self.assertEqual(result["range"], "full" if full else "limited")

    def test_static_chart(self):
        page = chart.html(plain=True)
        self.assertEqual(page.count('style="background:rgb('), 24)
        self.assertIn(page.split('<main>')[1].split('</main>')[0], chart.html())
        for tag in ('<script', '<aside', '<button'):
            self.assertNotIn(tag, page)

    def test_unknown_pattern_or_ambiguous_levels(self):
        a, b = [chart.expected("BT.709", f) for f in (True, False)]
        for sample in (b"", bytes(72), bytes(reversed(a)), [(x+y)//2 for x,y in zip(a,b)]):
            with self.assertRaises(ValueError):
                chart.identify(sample)
