"""Quality checks for the curated colloquial Italian supplement."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DICTIONARIES = ROOT / "resources" / "dictionaries"
SUPPLEMENT = DICTIONARIES / "weero_words.txt"
BASE = DICTIONARIES / "it_IT.txt"


class WeeroWordsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = SUPPLEMENT.read_bytes()
        cls.text = cls.raw.decode("utf-8")
        cls.words = cls.text.splitlines()
        cls.base_words = {line.split()[0] for line in BASE.read_text(encoding="utf-8").splitlines() if line.strip()}

    def test_utf8_one_lowercase_word_per_line(self):
        self.assertTrue(self.raw.endswith(b"\n"))
        self.assertGreaterEqual(len(self.words), 250)
        self.assertTrue(all(re.fullmatch(r"[a-zàèéìòóù]+", word) for word in self.words))
        self.assertTrue(all(word == word.lower() for word in self.words))

    def test_no_duplicates_or_base_dictionary_repeats(self):
        self.assertEqual(len(self.words), len(set(self.words)))
        self.assertFalse(set(self.words) & self.base_words)

    def test_generational_and_chat_registers_are_represented(self):
        expected = {
            "brother", "cringe", "delulu", "maranza", "matusa", "paninaro",
            "pischello", "sballo", "sticazzi", "tryhard", "yeet", "zuzzerellone",
        }
        self.assertTrue(expected <= (set(self.words) | self.base_words), expected - (set(self.words) | self.base_words))


if __name__ == "__main__":
    unittest.main()
