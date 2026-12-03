// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// A small QR code encoder for "Add from Phone" (SPEC-2026-11-27 §8.9): byte mode, error correction level M, versions
// 1–10 (up to 213 bytes — a share link is about 60). Written from ISO/IEC 18004: data bits, Reed–Solomon blocks over
// GF(256), function patterns, the zig-zag placement, the eight masks with the standard penalty rules, format and
// version bits.

#pragma once

#include <QByteArray>
#include <QString>

#include <vector>

namespace ncp::domain {

class PhoneUploadQr
{
public:
    /// The smallest code (version 1–10, level M) that holds `data`; `isNull()` when it is too long. `mask` −1 picks
    /// the mask with the lowest penalty, 0–7 forces one (tests).
    static PhoneUploadQr encode(const QByteArray &data, int mask = -1);
    static PhoneUploadQr encodeText(const QString &text) { return encode(text.toUtf8()); }

    /// Bytes a version holds at level M in byte mode.
    static int capacity(int version);
    static constexpr int minVersion = 1;
    static constexpr int maxVersion = 10;

    bool isNull() const { return m_size == 0; }
    int version() const { return m_version; }
    int size() const { return m_size; }
    int mask() const { return m_mask; }
    /// Dark module at column `x`, row `y`.
    bool module(int x, int y) const { return m_modules[size_t(y * m_size + x)]; }
    /// One line per row, "1" dark and "0" light (tests and fixtures).
    QString toText() const;

    // Building blocks, public for tests.
    /// Data codewords (mode, count, data, terminator, padding) for `version`.
    static QByteArray dataCodewords(const QByteArray &data, int version);
    /// Reed–Solomon remainder of `data` with `degree` error correction codewords.
    static QByteArray reedSolomon(const QByteArray &data, int degree);
    /// All codewords of `version`: data and error correction, split into blocks and interleaved.
    static QByteArray interleaved(const QByteArray &dataCodewords, int version);
    /// The 15 format bits for level M and `mask` (BCH code, XOR mask applied).
    static int formatBits(int mask);
    /// The 18 version bits (versions 7 and up).
    static int versionBits(int version);
    /// The penalty of the current modules (ISO 18004 §7.8.3).
    int penalty() const;

private:
    void drawFunctionPatterns();
    void drawFinder(int x, int y);
    void drawAlignment(int x, int y);
    void drawFormat(int mask);
    void drawVersion();
    void setFunction(int x, int y, bool dark);
    void placeData(const QByteArray &codewords);
    void applyMask(int mask);

    int m_version = 0;
    int m_size = 0;
    int m_mask = -1;
    std::vector<bool> m_modules;
    std::vector<bool> m_function;
};

} // namespace ncp::domain
