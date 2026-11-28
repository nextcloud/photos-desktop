#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# d8-quality: usage: perf-link-previews.py <account cache folder>
# Hard-links existing previews to the 100 000 synthetic items (file ids 10 000 000…, ETag "synthetic"); see PERFORMANCE.md.
import hashlib, os, sys
root = sys.argv[1]
h = hashlib.md5(b"synthetic").hexdigest()[:10]
for bucket in (64, 256, 1024):
    base = os.path.join(root, "previews", str(bucket))
    sources = [os.path.join(d, f) for d, _, fs in os.walk(base) for f in fs if "-" + h + "." not in f]
    if not sources:
        continue
    made = 0
    for i in range(100000):
        fid = 10000000 + i
        target = os.path.join(base, "%02x" % (fid % 256), "%d-%s.img" % (fid, h))
        if os.path.exists(target):
            continue
        os.makedirs(os.path.dirname(target), exist_ok=True)
        os.link(sources[i % len(sources)], target)
        made += 1
    print(bucket, len(sources), "sources,", made, "links made")
