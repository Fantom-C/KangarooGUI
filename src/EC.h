// Minimal secp256k1 elliptic curve arithmetic on top of lib/Int.
// Used by the C++ GUI application for start-point creation, jump table
// generation and collision verification.
#ifndef KANGAROO_EC_H
#define KANGAROO_EC_H

#include "Int.h"

struct ECPoint
{
	Int x;
	Int y;
	bool infinity;

	ECPoint();
	bool equals(const ECPoint& p);
};

namespace secp
{
	extern Int P;          // Field prime 2^256 - 2^32 - 977
	extern Int N;          // Group order
	extern ECPoint G;      // Generator

	void Init();                          // Sets up lib/Int field + K1 constants
	void Normalize(Int& v);               // v <- v mod P, v in [0, P)

	ECPoint Add(const ECPoint& p1, const ECPoint& p2);
	ECPoint Double(const ECPoint& p);
	ECPoint Mul(const ECPoint& p, Int k); // k >= 0, simple double-and-add
	ECPoint GetPub(Int k);                // k*G (k is reduced mod N)
	ECPoint Neg(const ECPoint& p);

	bool OnCurve(const ECPoint& p);
	bool GetY(const Int& x, bool isEven, Int& y);   // y^2 = x^3 + 7

	bool IsZero(const Int& v);
}

#endif // KANGAROO_EC_H
