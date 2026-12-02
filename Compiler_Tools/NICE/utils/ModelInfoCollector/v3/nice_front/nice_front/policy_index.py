"""policy_index.py - the policy knowledge base (the .md files in policy/) and BM25 search over it.

Pure Python: no embeddings, no extra packages. Blank-line separated paragraphs are the searchable passages."""  # what this file holds
import hashlib  # fingerprint of the policy text, written into design.json
import math  # logarithm for BM25
import re  # word splitting
from collections import Counter  # word counts
from pathlib import Path  # path handling

BUILTIN_DIR = Path(__file__).parent / "policy"  # the policy files that ship with the tool
_WORD = re.compile(r"[a-z0-9]+")  # a word = letters and digits; "s_valid" gives "s" and "valid"
_BM25_K1, _BM25_B = 1.5, 0.75  # standard BM25 settings


def _words(text):  # lower-case word list
    return _WORD.findall(text.lower())  # split on everything that is not a letter or digit


def load_policy(policy_dir=None):  # built-in topics, plus your own .md files (same topic name replaces the built-in one)
    topics = {}  # topic -> text
    folders = [BUILTIN_DIR] + ([Path(policy_dir)] if policy_dir else [])  # built-in first, yours second so it wins
    for folder in folders:  # each folder
        if not folder.is_dir():  # a typo must not silently fall back to the built-in text
            raise RuntimeError(f"policy folder {str(folder)!r} not found")  # stop with a clear message
        for f in sorted(folder.glob("*.md")):  # one topic per file
            name = f.stem.lower()  # topic name = file name
            if re.fullmatch(r"[a-z0-9_]+", name):  # topic names are plain words
                topics[name] = f.read_text()  # add or replace
    return topics  # topic -> text


class PolicyIndex:  # BM25 search over policy passages
    def __init__(self, topics):  # topics = {name: text}
        self.topics = dict(topics)  # kept for lookup_policy
        self.chunks = []  # passages: id, topic, text
        for topic in sorted(self.topics):  # fixed order = stable ids
            paras = [p.strip() for p in re.split(r"\n\s*\n", self.topics[topic]) if p.strip()]  # blank-line separated paragraphs
            for i, para in enumerate(paras):  # one passage per paragraph
                self.chunks.append({"id": f"{topic}#{i}", "topic": topic, "text": para})  # id like handshake#0
        self._tf = [Counter(_words(c["topic"] + " " + c["text"])) for c in self.chunks]  # word counts per passage (topic name is searchable)
        self._len = [sum(tf.values()) for tf in self._tf]  # passage lengths
        self._avg = sum(self._len) / len(self._len) if self._len else 0.0  # average length
        df = Counter()  # in how many passages does each word appear
        for tf in self._tf:  # every passage
            df.update(tf.keys())  # count once per passage
        n = len(self.chunks)  # number of passages
        self._idf = {w: math.log(1 + (n - d + 0.5) / (d + 0.5)) for w, d in df.items()}  # rare words weigh more
        blob = "\n".join(f"{t}\n{self.topics[t]}" for t in sorted(self.topics))  # all policy text
        self.digest = hashlib.sha256(blob.encode()).hexdigest()[:12]  # fingerprint written into design.json

    def search(self, query, k=3):  # best passages for a query, best first
        if not self.chunks:  # empty knowledge base
            return []  # nothing to find
        words = set(_words(query))  # each query word counts once
        scored = []  # (score, passage number)
        for i, tf in enumerate(self._tf):  # every passage
            s = 0.0  # BM25 score
            for w in words:  # every query word
                f = tf.get(w, 0)  # how often the passage has it
                if f:  # skip words the passage lacks
                    s += self._idf[w] * f * (_BM25_K1 + 1) / (f + _BM25_K1 * (1 - _BM25_B + _BM25_B * self._len[i] / self._avg))  # BM25 term
            if s > 0:  # at least one word matched
                scored.append((s, i))  # keep it
        scored.sort(key=lambda x: (-x[0], x[1]))  # best first, ties by position
        return [dict(self.chunks[i], score=round(s, 3)) for s, i in scored[:k]]  # passages with scores
