// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// QR code encoder (ISO/IEC 18004:2015), byte mode, level M, versions 1–10.

#include "PhoneUploadQr.h"

#include <array>
#include <cstdlib>
#include <limits>

namespace ncp::domain {

namespace {

// Level M, index = version (0 unused).
constexpr std::array<int, 11> ecCodewordsPerBlock{0, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26};
constexpr std::array<int, 11> blockCount{0, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5};

/// Modules that carry codewords (everything but function patterns, format and version areas).
int rawDataModules(int version)
{
    int result = (16 * version + 128) * version + 64;
    if (version >= 2) {
        const int alignments = version / 7 + 2;
        result -= (25 * alignments - 10) * alignments - 55;
        if (version >= 7)
            result -= 36;
    }
    return result;
}

int totalCodewords(int version)
{
    return rawDataModules(version) / 8;
}

int dataCodewordCount(int version)
{
    return totalCodewords(version) - ecCodewordsPerBlock[size_t(version)] * blockCount[size_t(version)];
}

int countBits(int version)
{
    return version <= 9 ? 8 : 16;
}

/// Centres of the alignment patterns in each direction.
std::vector<int> alignmentPositions(int version)
{
    if (version == 1)
        return {};
    const int count = version / 7 + 2;
    const int size = version * 4 + 17;
    // The spacing of versions up to 40 (ISO 18004 Annex E): even steps from the last towards the first.
    const int step = (version * 8 + count * 3 + 5) / (count * 4 - 4) * 2;
    std::vector<int> result(static_cast<size_t>(count));
    result[0] = 6;
    for (int i = count - 1, position = size - 7; i >= 1; --i, position -= step)
        result[size_t(i)] = position;
    return result;
}

/// Multiplication in GF(2^8) modulo x^8 + x^4 + x^3 + x^2 + 1.
quint8 gfMultiply(quint8 x, quint8 y)
{
    int z = 0;
    for (int i = 7; i >= 0; --i) {
        z = (z << 1) ^ ((z >> 7) * 0x11D);
        z ^= ((y >> i) & 1) * x;
    }
    return quint8(z);
}

bool bit(int value, int index)
{
    return ((value >> index) & 1) != 0;
}

} // namespace

int PhoneUploadQr::capacity(int version)
{
    if (version < minVersion || version > maxVersion)
        return 0;
    return (dataCodewordCount(version) * 8 - 4 - countBits(version)) / 8;
}

QByteArray PhoneUploadQr::dataCodewords(const QByteArray &data, int version)
{
    std::vector<bool> bits;
    const auto append = [&bits](int value, int length) {
        for (int i = length - 1; i >= 0; --i)
            bits.push_back(bit(value, i));
    };
    append(0b0100, 4); // byte mode
    append(int(data.size()), countBits(version));
    for (const char byte : data)
        append(quint8(byte), 8);
    const int capacityBits = dataCodewordCount(version) * 8;
    // Terminator (up to four zeros), then zeros to the byte boundary.
    append(0, std::min(4, capacityBits - int(bits.size())));
    append(0, (8 - int(bits.size()) % 8) % 8);
    QByteArray result;
    for (size_t i = 0; i < bits.size(); i += 8) {
        int byte = 0;
        for (size_t j = 0; j < 8; ++j)
            byte = (byte << 1) | (bits[i + j] ? 1 : 0);
        result.append(char(byte));
    }
    // Pad codewords 0xEC 0x11 alternately.
    for (bool even = true; result.size() < dataCodewordCount(version); even = !even)
        result.append(char(even ? 0xEC : 0x11));
    return result;
}

QByteArray PhoneUploadQr::reedSolomon(const QByteArray &data, int degree)
{
    // The generator polynomial (x - α^0)(x - α^1)…(x - α^(degree-1)), leading coefficient left out.
    std::vector<quint8> generator(size_t(degree), 0);
    generator[size_t(degree - 1)] = 1;
    quint8 root = 1;
    for (int i = 0; i < degree; ++i) {
        for (int j = 0; j < degree; ++j) {
            generator[size_t(j)] = gfMultiply(generator[size_t(j)], root);
            if (j + 1 < degree)
                generator[size_t(j)] ^= generator[size_t(j + 1)];
        }
        root = gfMultiply(root, 0x02);
    }
    std::vector<quint8> remainder(size_t(degree), 0);
    for (const char byte : data) {
        const quint8 factor = quint8(byte) ^ remainder.front();
        remainder.erase(remainder.begin());
        remainder.push_back(0);
        for (int i = 0; i < degree; ++i)
            remainder[size_t(i)] ^= gfMultiply(generator[size_t(i)], factor);
    }
    QByteArray result;
    for (const quint8 value : remainder)
        result.append(char(value));
    return result;
}

QByteArray PhoneUploadQr::interleaved(const QByteArray &dataCodewords, int version)
{
    const int blocks = blockCount[size_t(version)];
    const int ecLength = ecCodewordsPerBlock[size_t(version)];
    const int total = totalCodewords(version);
    const int shortBlocks = blocks - total % blocks;
    const int shortLength = total / blocks; // data and error correction of a short block
    std::vector<QByteArray> data;
    std::vector<QByteArray> ec;
    int offset = 0;
    for (int i = 0; i < blocks; ++i) {
        const int length = shortLength - ecLength + (i < shortBlocks ? 0 : 1);
        const QByteArray block = dataCodewords.mid(offset, length);
        offset += length;
        data.push_back(block);
        ec.push_back(reedSolomon(block, ecLength));
    }
    QByteArray result;
    for (int i = 0; i <= shortLength - ecLength; ++i) {
        for (const auto &block : data) {
            if (i < block.size())
                result.append(block[i]);
        }
    }
    for (int i = 0; i < ecLength; ++i) {
        for (const auto &block : ec)
            result.append(block[i]);
    }
    return result;
}

int PhoneUploadQr::formatBits(int mask)
{
    const int data = (0b00 << 3) | mask; // level M is 00
    int remainder = data;
    for (int i = 0; i < 10; ++i)
        remainder = (remainder << 1) ^ ((remainder >> 9) * 0x537);
    return ((data << 10) | remainder) ^ 0x5412;
}

int PhoneUploadQr::versionBits(int version)
{
    int remainder = version;
    for (int i = 0; i < 12; ++i)
        remainder = (remainder << 1) ^ ((remainder >> 11) * 0x1F25);
    return (version << 12) | remainder;
}

PhoneUploadQr PhoneUploadQr::encode(const QByteArray &data, int mask)
{
    PhoneUploadQr code;
    int version = minVersion;
    while (version <= maxVersion && capacity(version) < data.size())
        ++version;
    if (version > maxVersion)
        return code;
    code.m_version = version;
    code.m_size = version * 4 + 17;
    code.m_modules.assign(size_t(code.m_size * code.m_size), false);
    code.m_function.assign(size_t(code.m_size * code.m_size), false);
    code.drawFunctionPatterns();
    code.placeData(interleaved(dataCodewords(data, version), version));
    if (mask < 0 || mask > 7) {
        int bestPenalty = std::numeric_limits<int>::max();
        for (int candidate = 0; candidate < 8; ++candidate) {
            code.applyMask(candidate);
            code.drawFormat(candidate);
            const int score = code.penalty();
            if (score < bestPenalty) {
                bestPenalty = score;
                mask = candidate;
            }
            code.applyMask(candidate); // XOR again: undone
        }
    }
    code.m_mask = mask;
    code.applyMask(mask);
    code.drawFormat(mask);
    return code;
}

QString PhoneUploadQr::toText() const
{
    QString text;
    for (int y = 0; y < m_size; ++y) {
        for (int x = 0; x < m_size; ++x)
            text.append(module(x, y) ? u'1' : u'0');
        text.append(u'\n');
    }
    return text;
}

void PhoneUploadQr::setFunction(int x, int y, bool dark)
{
    m_modules[size_t(y * m_size + x)] = dark;
    m_function[size_t(y * m_size + x)] = true;
}

void PhoneUploadQr::drawFunctionPatterns()
{
    // Timing patterns.
    for (int i = 0; i < m_size; ++i) {
        setFunction(6, i, i % 2 == 0);
        setFunction(i, 6, i % 2 == 0);
    }
    // Finder patterns with their separators (they overwrite the timing patterns' ends).
    drawFinder(3, 3);
    drawFinder(m_size - 4, 3);
    drawFinder(3, m_size - 4);
    // Alignment patterns, except where they would overlap a finder.
    const auto positions = alignmentPositions(m_version);
    const int count = int(positions.size());
    for (int i = 0; i < count; ++i) {
        for (int j = 0; j < count; ++j) {
            if ((i == 0 && j == 0) || (i == 0 && j == count - 1) || (i == count - 1 && j == 0))
                continue;
            drawAlignment(positions[size_t(i)], positions[size_t(j)]);
        }
    }
    // Reserve the format areas (drawn for real with the mask) and draw the version blocks.
    drawFormat(0);
    drawVersion();
}

void PhoneUploadQr::drawFinder(int x, int y)
{
    for (int dy = -4; dy <= 4; ++dy) {
        for (int dx = -4; dx <= 4; ++dx) {
            const int distance = std::max(std::abs(dx), std::abs(dy));
            const int xx = x + dx;
            const int yy = y + dy;
            if (xx >= 0 && xx < m_size && yy >= 0 && yy < m_size)
                setFunction(xx, yy, distance != 2 && distance != 4);
        }
    }
}

void PhoneUploadQr::drawAlignment(int x, int y)
{
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx)
            setFunction(x + dx, y + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
    }
}

void PhoneUploadQr::drawFormat(int mask)
{
    const int bits = formatBits(mask);
    // Next to the top-left finder.
    for (int i = 0; i <= 5; ++i)
        setFunction(8, i, bit(bits, i));
    setFunction(8, 7, bit(bits, 6));
    setFunction(8, 8, bit(bits, 7));
    setFunction(7, 8, bit(bits, 8));
    for (int i = 9; i < 15; ++i)
        setFunction(14 - i, 8, bit(bits, i));
    // Below the top-right and right of the bottom-left finder.
    for (int i = 0; i < 8; ++i)
        setFunction(m_size - 1 - i, 8, bit(bits, i));
    for (int i = 8; i < 15; ++i)
        setFunction(8, m_size - 15 + i, bit(bits, i));
    setFunction(8, m_size - 8, true); // the dark module
}

void PhoneUploadQr::drawVersion()
{
    if (m_version < 7)
        return;
    const int bits = versionBits(m_version);
    for (int i = 0; i < 18; ++i) {
        const bool dark = bit(bits, i);
        const int a = m_size - 11 + i % 3;
        const int b = i / 3;
        setFunction(a, b, dark);
        setFunction(b, a, dark);
    }
}

void PhoneUploadQr::placeData(const QByteArray &codewords)
{
    const int totalBits = int(codewords.size()) * 8;
    int index = 0;
    // Column pairs from the right, skipping the vertical timing pattern; up and down in turn.
    for (int right = m_size - 1; right >= 1; right -= 2) {
        if (right == 6)
            right = 5;
        const bool upward = ((right + 1) & 2) == 0;
        for (int vertical = 0; vertical < m_size; ++vertical) {
            for (int j = 0; j < 2; ++j) {
                const int x = right - j;
                const int y = upward ? m_size - 1 - vertical : vertical;
                if (m_function[size_t(y * m_size + x)] || index >= totalBits)
                    continue;
                m_modules[size_t(y * m_size + x)] = bit(quint8(codewords[index >> 3]), 7 - (index & 7));
                ++index;
            }
        }
    }
}

void PhoneUploadQr::applyMask(int mask)
{
    for (int y = 0; y < m_size; ++y) {
        for (int x = 0; x < m_size; ++x) {
            bool invert = false;
            switch (mask) {
            case 0: invert = (x + y) % 2 == 0; break;
            case 1: invert = y % 2 == 0; break;
            case 2: invert = x % 3 == 0; break;
            case 3: invert = (x + y) % 3 == 0; break;
            case 4: invert = (x / 3 + y / 2) % 2 == 0; break;
            case 5: invert = x * y % 2 + x * y % 3 == 0; break;
            case 6: invert = (x * y % 2 + x * y % 3) % 2 == 0; break;
            case 7: invert = ((x + y) % 2 + x * y % 3) % 2 == 0; break;
            default: break;
            }
            const size_t i = size_t(y * m_size + x);
            if (invert && !m_function[i])
                m_modules[i] = !m_modules[i];
        }
    }
}

int PhoneUploadQr::penalty() const
{
    constexpr int n1 = 3, n2 = 3, n3 = 40, n4 = 10;
    int result = 0;
    const int size = m_size;

    // Finder-like patterns (1:1:3:1:1 with four light modules on one side), counted from a history of run lengths.
    using History = std::array<int, 7>;
    const auto addHistory = [size](int run, History &history) {
        if (history[0] == 0)
            run += size; // the light border before the first run
        for (int i = 6; i > 0; --i)
            history[size_t(i)] = history[size_t(i - 1)];
        history[0] = run;
    };
    const auto countPatterns = [](const History &h) {
        const int n = h[1];
        const bool core = n > 0 && h[2] == n && h[3] == n * 3 && h[4] == n && h[5] == n;
        return (core && h[0] >= n * 4 && h[6] >= n ? 1 : 0) + (core && h[6] >= n * 4 && h[0] >= n ? 1 : 0);
    };
    const auto line = [&](bool rows) {
        for (int a = 0; a < size; ++a) {
            bool runColor = false;
            int run = 0;
            History history{};
            for (int b = 0; b < size; ++b) {
                const bool dark = rows ? module(b, a) : module(a, b);
                if (dark == runColor) {
                    ++run;
                    if (run == 5)
                        result += n1;
                    else if (run > 5)
                        ++result;
                } else {
                    addHistory(run, history);
                    if (!runColor)
                        result += countPatterns(history) * n3;
                    runColor = dark;
                    run = 1;
                }
            }
            // The light border after the last run.
            if (runColor) {
                addHistory(run, history);
                run = 0;
            }
            run += size;
            addHistory(run, history);
            result += countPatterns(history) * n3;
        }
    };
    line(true);
    line(false);

    // 2×2 blocks of one colour.
    for (int y = 0; y < size - 1; ++y) {
        for (int x = 0; x < size - 1; ++x) {
            const bool c = module(x, y);
            if (c == module(x + 1, y) && c == module(x, y + 1) && c == module(x + 1, y + 1))
                result += n2;
        }
    }

    // Balance of dark and light: 10 points per 5 % away from half.
    int dark = 0;
    for (const bool m : m_modules)
        dark += m ? 1 : 0;
    const int total = size * size;
    const int k = (std::abs(dark * 20 - total * 10) + total - 1) / total - 1;
    result += k * n4;
    return result;
}

} // namespace ncp::domain
