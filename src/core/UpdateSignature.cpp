// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The verification half of Ed25519 (RFC 8032), ported from TweetNaCl (Bernstein, van Gastel, Janssen, Lange, Schwabe,
// Smetsers; public domain), `crypto_sign_open` and the field and group arithmetic it needs. SHA-512 from Qt.
// Not constant time; verification handles only public data.

#include "UpdateSignature.h"

#include <QCryptographicHash>

#include <array>
#include <cstdint>

namespace ncp::core::updates {

namespace {

using i64 = std::int64_t;
using u8 = std::uint8_t;
using Field = std::array<i64, 16>;
using Point = std::array<Field, 4>;

constexpr Field gf0{};
constexpr Field gf1{1};
constexpr Field D{0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070,
                  0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203};
constexpr Field D2{0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0,
                   0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406};
constexpr Field X{0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c,
                  0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169};
constexpr Field Y{0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666,
                  0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666};
constexpr Field I{0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43,
                  0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83};
constexpr i64 L[32] = {0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
                       0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0x10};

bool equal32(const u8 *x, const u8 *y)
{
    unsigned difference = 0;
    for (int i = 0; i < 32; ++i)
        difference |= unsigned(x[i] ^ y[i]);
    return difference == 0;
}

void carry(Field &o)
{
    for (int i = 0; i < 16; ++i) {
        o[i] += i64(1) << 16;
        const i64 c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c * 65536;
    }
}

void select(Field &p, Field &q, int b)
{
    const i64 c = ~(i64(b) - 1);
    for (int i = 0; i < 16; ++i) {
        const i64 t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

void pack25519(u8 *o, const Field &n)
{
    Field m{};
    Field t = n;
    carry(t);
    carry(t);
    carry(t);
    for (int j = 0; j < 2; ++j) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; ++i) {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        const int b = int((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        select(t, m, 1 - b);
    }
    for (int i = 0; i < 16; ++i) {
        o[2 * i] = u8(t[i] & 0xff);
        o[2 * i + 1] = u8((t[i] >> 8) & 0xff);
    }
}

bool notEqual(const Field &a, const Field &b)
{
    u8 c[32];
    u8 d[32];
    pack25519(c, a);
    pack25519(d, b);
    return !equal32(c, d);
}

u8 parity(const Field &a)
{
    u8 d[32];
    pack25519(d, a);
    return d[0] & 1;
}

void unpack25519(Field &o, const u8 *n)
{
    for (int i = 0; i < 16; ++i)
        o[i] = n[2 * i] + (i64(n[2 * i + 1]) << 8);
    o[15] &= 0x7fff;
}

void add(Field &o, const Field &a, const Field &b)
{
    for (int i = 0; i < 16; ++i)
        o[i] = a[i] + b[i];
}

void subtract(Field &o, const Field &a, const Field &b)
{
    for (int i = 0; i < 16; ++i)
        o[i] = a[i] - b[i];
}

void multiply(Field &o, const Field &a, const Field &b)
{
    i64 t[31] = {};
    for (int i = 0; i < 16; ++i) {
        for (int j = 0; j < 16; ++j)
            t[i + j] += a[i] * b[j];
    }
    for (int i = 0; i < 15; ++i)
        t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; ++i)
        o[i] = t[i];
    carry(o);
    carry(o);
}

void square(Field &o, const Field &a)
{
    multiply(o, a, a);
}

void invert(Field &o, const Field &input)
{
    Field c = input;
    for (int a = 253; a >= 0; --a) {
        square(c, c);
        if (a != 2 && a != 4)
            multiply(c, c, input);
    }
    o = c;
}

void pow2523(Field &o, const Field &input)
{
    Field c = input;
    for (int a = 250; a >= 0; --a) {
        square(c, c);
        if (a != 1)
            multiply(c, c, input);
    }
    o = c;
}

void addPoints(Point &p, const Point &q)
{
    Field a{}, b{}, c{}, d{}, t{}, e{}, f{}, g{}, h{};
    subtract(a, p[1], p[0]);
    subtract(t, q[1], q[0]);
    multiply(a, a, t);
    add(b, p[0], p[1]);
    add(t, q[0], q[1]);
    multiply(b, b, t);
    multiply(c, p[3], q[3]);
    multiply(c, c, D2);
    multiply(d, p[2], q[2]);
    add(d, d, d);
    subtract(e, b, a);
    subtract(f, d, c);
    add(g, d, c);
    add(h, b, a);
    multiply(p[0], e, f);
    multiply(p[1], h, g);
    multiply(p[2], g, f);
    multiply(p[3], e, h);
}

void swapPoints(Point &p, Point &q, u8 b)
{
    for (int i = 0; i < 4; ++i)
        select(p[i], q[i], b);
}

void packPoint(u8 *r, const Point &p)
{
    Field tx{}, ty{}, zi{};
    invert(zi, p[2]);
    multiply(tx, p[0], zi);
    multiply(ty, p[1], zi);
    pack25519(r, ty);
    r[31] ^= u8(parity(tx) << 7);
}

void scalarMultiply(Point &p, Point &q, const u8 *s)
{
    p = {gf0, gf1, gf1, gf0};
    for (int i = 255; i >= 0; --i) {
        const u8 b = (s[i / 8] >> (i & 7)) & 1;
        swapPoints(p, q, b);
        addPoints(q, p);
        addPoints(p, p);
        swapPoints(p, q, b);
    }
}

void scalarBase(Point &p, const u8 *s)
{
    Point q{X, Y, gf1, gf0};
    multiply(q[3], X, Y);
    scalarMultiply(p, q, s);
}

void modL(u8 *r, i64 x[64])
{
    i64 c = 0;
    for (int i = 63; i >= 32; --i) {
        c = 0;
        int j = i - 32;
        for (; j < i - 12; ++j) {
            x[j] += c - 16 * x[i] * L[j - (i - 32)];
            c = (x[j] + 128) >> 8;
            x[j] -= c * 256;
        }
        x[j] += c;
        x[i] = 0;
    }
    c = 0;
    for (int j = 0; j < 32; ++j) {
        x[j] += c - (x[31] >> 4) * L[j];
        c = x[j] >> 8;
        x[j] &= 255;
    }
    for (int j = 0; j < 32; ++j)
        x[j] -= c * L[j];
    for (int i = 0; i < 32; ++i) {
        x[i + 1] += x[i] >> 8;
        r[i] = u8(x[i] & 255);
    }
}

void reduce(u8 *r)
{
    i64 x[64];
    for (int i = 0; i < 64; ++i)
        x[i] = r[i];
    for (int i = 0; i < 64; ++i)
        r[i] = 0;
    modL(r, x);
}

/// The negated point of an encoded public key; false when the encoding is not a curve point.
bool unpackNegated(Point &r, const u8 *p)
{
    Field t{}, check{}, num{}, den{}, den2{}, den4{}, den6{};
    r[2] = gf1;
    unpack25519(r[1], p);
    square(num, r[1]);
    multiply(den, num, D);
    subtract(num, num, r[2]);
    add(den, r[2], den);

    square(den2, den);
    square(den4, den2);
    multiply(den6, den4, den2);
    multiply(t, den6, num);
    multiply(t, t, den);

    pow2523(t, t);
    multiply(t, t, num);
    multiply(t, t, den);
    multiply(t, t, den);
    multiply(r[0], t, den);

    square(check, r[0]);
    multiply(check, check, den);
    if (notEqual(check, num))
        multiply(r[0], r[0], I);

    square(check, r[0]);
    multiply(check, check, den);
    if (notEqual(check, num))
        return false;

    if (parity(r[0]) == (p[31] >> 7))
        subtract(r[0], gf0, r[0]);

    multiply(r[3], r[0], r[1]);
    return true;
}

} // namespace

bool verifyEd25519(const QByteArray &message, const QByteArray &signature, const QByteArray &publicKey)
{
    if (signature.size() != 64 || publicKey.size() != 32)
        return false;
    const auto *sig = reinterpret_cast<const u8 *>(signature.constData());
    const auto *key = reinterpret_cast<const u8 *>(publicKey.constData());
    // The scalar s must be below 2^253 (TweetNaCl does not check; this rejects the trivially malleable forms).
    if (sig[63] & 0xe0)
        return false;

    Point q{};
    if (!unpackNegated(q, key))
        return false;

    QCryptographicHash sha(QCryptographicHash::Sha512);
    sha.addData(signature.first(32));
    sha.addData(publicKey);
    sha.addData(message);
    QByteArray digest = sha.result();
    auto *h = reinterpret_cast<u8 *>(digest.data());
    reduce(h);

    Point p{};
    scalarMultiply(p, q, h);
    Point base{};
    scalarBase(base, sig + 32);
    addPoints(p, base);
    u8 t[32];
    packPoint(t, p);
    return equal32(sig, t);
}

} // namespace ncp::core::updates
