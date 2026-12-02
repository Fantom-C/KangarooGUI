#include "EC.h"
#include <string.h>

ECPoint::ECPoint()
{
	infinity = true;
	x.SetInt32(0);
	y.SetInt32(0);
}

bool ECPoint::equals(const ECPoint& p)
{
	if (infinity || p.infinity)
		return infinity == p.infinity;
	Int px((Int*)&p.x);
	Int py((Int*)&p.y);
	return x.IsEqual(&px) && y.IsEqual(&py);
}

namespace secp
{
	Int P;
	Int N;
	ECPoint G;

	namespace { void buildGTable(); }   // filled in Init(), used by GetPub()

	void Init()
	{
		static bool done = false;
		if (done)
			return;
		done = true;

		P.SetBase16("FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEFFFFFC2F");
		Int::SetupField(&P);

		N.SetBase16("FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEBAAEDCE6AF48A03BBFD25E8CD0364141");
		Int::InitK1(&N);

		G.x.SetBase16("79BE667EF9DCBBAC55A06295CE870B07029BFCDB2DCE28D959F2815B16F81798");
		G.y.SetBase16("483ADA7726A3C4655DA4FBFC0E1108A8FD17B448A68554199C47D08FFB10D4B8");
		Normalize(G.x);
		Normalize(G.y);
		G.infinity = false;

		// Precompute the fixed-base table for k*G (needs G itself, so it has to
		// happen here rather than lazily on the first GetPub()).
		buildGTable();
	}

	void Normalize(Int& v)
	{
		// Our Montgomery helpers may leave the value in [0, 2^256).
		// P > 2^255 so at most one subtraction is needed.
		Int t;
		t.Sub(&v, &P);
		if (!t.IsNegative())
			v.Set(&t);
	}

	bool IsZero(const Int& v)
	{
		return v.bits64[0] == 0 && v.bits64[1] == 0 && v.bits64[2] == 0 &&
			v.bits64[3] == 0 && v.bits64[4] == 0;
	}

	ECPoint Neg(const ECPoint& p)
	{
		ECPoint r;
		if (p.infinity)
			return r;
		r.x.Set((Int*)&p.x);
		r.y.Set((Int*)&p.y);
		if (!r.y.IsZero())
			r.y.ModNeg();
		r.infinity = false;
		return r;
	}

	ECPoint Double(const ECPoint& p)
	{
		ECPoint r;
		if (p.infinity)
			return r;

		Int ax;
		Int ay;
		ax.Set((Int*)&p.x);
		ay.Set((Int*)&p.y);
		Normalize(ax);
		Normalize(ay);
		if (ay.IsZero())
			return r;

		Int two(&ay);
		two.ModAdd(&ay);                 // 2y
		Int inv(&two);
		inv.ModInv();
		if (inv.IsZero())
			return r;

		Int x2;
		x2.ModSquareK1(&ax);             // x^2
		Normalize(x2);
		Int num(&x2);
		num.ModAdd(&x2);                 // 2x^2
		num.ModAdd(&x2);                 // 3x^2
		Normalize(num);

		Int s;
		s.ModMulK1(&num, &inv);
		Normalize(s);

		Int x3;
		x3.ModSquareK1(&s);
		x3.ModSub(&ax);
		x3.ModSub(&ax);
		Normalize(x3);

		Int y3;
		y3.ModSub(&ax, &x3);
		y3.ModMulK1(&y3, &s);
		y3.ModSub(&ay);
		Normalize(y3);

		r.x.Set(&x3);
		r.y.Set(&y3);
		r.infinity = false;
		return r;
	}

	ECPoint Add(const ECPoint& p1, const ECPoint& p2)
	{
		ECPoint r;
		if (p1.infinity)
			return p2;
		if (p2.infinity)
			return p1;

		Int x1;
		Int y1;
		Int x2;
		Int y2;
		x1.Set((Int*)&p1.x);
		y1.Set((Int*)&p1.y);
		x2.Set((Int*)&p2.x);
		y2.Set((Int*)&p2.y);
		Normalize(x1); Normalize(y1); Normalize(x2); Normalize(y2);

		Int dx;
		dx.ModSub(&x2, &x1);
		if (dx.IsZero())
		{
			if (y1.IsEqual(&y2))
			{
				ECPoint tmp;
				tmp.x.Set(&x1);
				tmp.y.Set(&y1);
				tmp.infinity = false;
				return Double(tmp);
			}
			return r; // P + (-P) = infinity
		}

		Int dy;
		dy.ModSub(&y2, &y1);
		Int inv(&dx);
		inv.ModInv();
		if (inv.IsZero())
			return r;

		Int s;
		s.ModMulK1(&dy, &inv);
		Normalize(s);

		Int x3;
		x3.ModSquareK1(&s);
		x3.ModSub(&x1);
		x3.ModSub(&x2);
		Normalize(x3);

		Int y3;
		y3.ModSub(&x1, &x3);
		y3.ModMulK1(&y3, &s);
		y3.ModSub(&y1);
		Normalize(y3);

		r.x.Set(&x3);
		r.y.Set(&y3);
		r.infinity = false;
		return r;
	}

	// -----------------------------------------------------------------------
	// Jacobian coordinates (curve a = 0). Affine Add/Double need one field
	// inversion each (~1.3 us here), so a 256-bit double-and-add used to cost
	// ~570 us per GetPub(). In Jacobian we invert once at the end, and k*G uses
	// a precomputed 4-bit window table, which makes GetPub() ~20x faster.
	// -----------------------------------------------------------------------
	namespace
	{
		struct Jac
		{
			Int X, Y, Z;          // Z == 0 => point at infinity
		};

		void jacInfinity(Jac& r)
		{
			r.X.SetInt32(0);
			r.Y.SetInt32(0);
			r.Z.SetInt32(0);
		}

		void jacFromAffine(Jac& r, const Int& x, const Int& y)
		{
			r.X.Set((Int*)&x);
			r.Y.Set((Int*)&y);
			r.Z.SetInt32(1);
		}

		bool jacIsInfinity(Jac& p)
		{
			return p.Z.IsZero();
		}

		// r = 2*p
		void jacDouble(Jac& r, Jac& p)
		{
			if (jacIsInfinity(p) || p.Y.IsZero())
			{
				jacInfinity(r);
				return;
			}
			Int A, B, C, D, E, F, T, X3, Y3, Z3;
			A.ModSquareK1((Int*)&p.X);            // X1^2
			Normalize(A);
			B.ModSquareK1((Int*)&p.Y);            // Y1^2
			Normalize(B);
			C.ModSquareK1(&B);                    // Y1^4
			Normalize(C);
			T.ModAdd((Int*)&p.X, &B);             // X1 + Y1^2
			Normalize(T);
			D.ModSquareK1(&T);
			Normalize(D);
			D.ModSub(&A);
			D.ModSub(&C);                         // (X1+B)^2 - A - C
			Normalize(D);
			D.ModDouble();
			Normalize(D);
			E.ModAdd(&A, &A);                     // 3*X1^2
			E.ModAdd(&A);
			Normalize(E);
			F.ModSquareK1(&E);
			Normalize(F);
			X3.ModSub(&F, &D);                    // F - 2D
			X3.ModSub(&D);
			Normalize(X3);
			T.ModSub(&D, &X3);                    // D - X3
			Normalize(T);
			Y3.ModMulK1(&E, &T);
			Normalize(Y3);
			C.ModAdd(&C, &C);                     // 8*Y1^4
			C.ModAdd(&C);
			C.ModAdd(&C);
			Normalize(C);
			Y3.ModSub(&C);
			Normalize(Y3);
			Z3.ModMulK1((Int*)&p.Y, (Int*)&p.Z);  // 2*Y1*Z1
			Normalize(Z3);
			Z3.ModDouble();
			Normalize(Z3);
			r.X.Set(&X3);
			r.Y.Set(&Y3);
			r.Z.Set(&Z3);
		}

		// r = p + q, q given in affine coordinates
		void jacAddAffine(Jac& r, Jac& p, const Int& qx, const Int& qy)
		{
			if (jacIsInfinity(p))
			{
				jacFromAffine(r, qx, qy);
				return;
			}
			Int Z1Z1, U2, S2, H, R, HH, HHH, V, X3, Y3, Z3, T;
			Z1Z1.ModSquareK1((Int*)&p.Z);
			Normalize(Z1Z1);
			U2.ModMulK1((Int*)&qx, &Z1Z1);        // x2*Z1^2
			Normalize(U2);
			S2.ModMulK1((Int*)&p.Z, &Z1Z1);
			Normalize(S2);
			S2.ModMulK1((Int*)&qy, &S2);          // y2*Z1^3
			Normalize(S2);
			H.ModSub(&U2, (Int*)&p.X);
			Normalize(H);
			R.ModSub(&S2, (Int*)&p.Y);
			Normalize(R);
			if (H.IsZero())
			{
				if (R.IsZero())
					jacDouble(r, p);              // same point
				else
					jacInfinity(r);               // P + (-P)
				return;
			}
			HH.ModSquareK1(&H);
			Normalize(HH);
			HHH.ModMulK1(&H, &HH);
			Normalize(HHH);
			V.ModMulK1((Int*)&p.X, &HH);
			Normalize(V);
			X3.ModSquareK1(&R);
			Normalize(X3);
			X3.ModSub(&HHH);
			X3.ModSub(&V);
			X3.ModSub(&V);                        // R^2 - HHH - 2V
			Normalize(X3);
			T.ModSub(&V, &X3);
			Normalize(T);
			Y3.ModMulK1(&R, &T);
			Normalize(Y3);
			T.ModMulK1((Int*)&p.Y, &HHH);
			Normalize(T);
			Y3.ModSub(&T);                        // R*(V-X3) - Y1*HHH
			Normalize(Y3);
			Z3.ModMulK1((Int*)&p.Z, &H);
			Normalize(Z3);
			r.X.Set(&X3);
			r.Y.Set(&Y3);
			r.Z.Set(&Z3);
		}

		// r = p + q, both Jacobian
		void jacAdd(Jac& r, Jac& p, Jac& q)
		{
			if (jacIsInfinity(p))
			{
				r.X.Set((Int*)&q.X);
				r.Y.Set((Int*)&q.Y);
				r.Z.Set((Int*)&q.Z);
				return;
			}
			if (jacIsInfinity(q))
			{
				r.X.Set((Int*)&p.X);
				r.Y.Set((Int*)&p.Y);
				r.Z.Set((Int*)&p.Z);
				return;
			}
			Int Z1Z1, Z2Z2, U1, U2, S1, S2, H, R, HH, HHH, V, X3, Y3, Z3, T;
			Z1Z1.ModSquareK1((Int*)&p.Z);
			Normalize(Z1Z1);
			Z2Z2.ModSquareK1((Int*)&q.Z);
			Normalize(Z2Z2);
			U1.ModMulK1((Int*)&p.X, &Z2Z2);
			Normalize(U1);
			U2.ModMulK1((Int*)&q.X, &Z1Z1);
			Normalize(U2);
			S1.ModMulK1((Int*)&p.Z, &Z2Z2);
			Normalize(S1);
			S1.ModMulK1((Int*)&p.Y, &S1);
			Normalize(S1);
			S2.ModMulK1((Int*)&q.Z, &Z1Z1);
			Normalize(S2);
			S2.ModMulK1((Int*)&q.Y, &S2);
			Normalize(S2);
			H.ModSub(&U2, &U1);
			Normalize(H);
			R.ModSub(&S2, &S1);
			Normalize(R);
			if (H.IsZero())
			{
				if (R.IsZero())
					jacDouble(r, p);
				else
					jacInfinity(r);
				return;
			}
			HH.ModSquareK1(&H);
			Normalize(HH);
			HHH.ModMulK1(&H, &HH);
			Normalize(HHH);
			V.ModMulK1(&U1, &HH);
			Normalize(V);
			X3.ModSquareK1(&R);
			Normalize(X3);
			X3.ModSub(&HHH);
			X3.ModSub(&V);
			X3.ModSub(&V);
			Normalize(X3);
			T.ModSub(&V, &X3);
			Normalize(T);
			Y3.ModMulK1(&R, &T);
			Normalize(Y3);
			T.ModMulK1(&S1, &HHH);
			Normalize(T);
			Y3.ModSub(&T);
			Normalize(Y3);
			Z3.ModMulK1((Int*)&p.Z, (Int*)&q.Z);
			Normalize(Z3);
			Z3.ModMulK1(&H);
			Normalize(Z3);
			r.X.Set(&X3);
			r.Y.Set(&Y3);
			r.Z.Set(&Z3);
		}

		// Jacobian -> affine (the single inversion of one multiplication)
		void jacToAffine(ECPoint& out, Jac& p)
		{
			if (jacIsInfinity(p))
			{
				out.infinity = true;
				out.x.SetInt32(0);
				out.y.SetInt32(0);
				return;
			}
			Int z((Int*)&p.Z);
			z.ModInv();
			Int z2, z3, x, y;
			z2.ModSquareK1(&z);
			Normalize(z2);
			z3.ModMulK1(&z2, &z);
			Normalize(z3);
			x.ModMulK1((Int*)&p.X, &z2);
			Normalize(x);
			y.ModMulK1((Int*)&p.Y, &z3);
			Normalize(y);
			out.x.Set(&x);
			out.y.Set(&y);
			out.infinity = false;
		}

		// Fixed-base table for G: gTable[w][d-1] = d * 16^w * G (affine),
		// w = 0..63, d = 1..15. Built once (~2 ms) in Init().
		const int kWinBits = 4;
		const int kWinCount = 64;              // 64 windows * 4 bits = 256 bits
		const int kWinVals = 15;
		ECPoint gTable[kWinCount][kWinVals];
		bool gTableReady = false;

		void buildGTable()
		{
			ECPoint base = G;                  // 16^0 * G
			for (int w = 0; w < kWinCount; w++)
			{
				ECPoint acc = base;
				gTable[w][0] = acc;            // 1 * base
				for (int d = 2; d <= kWinVals; d++)
				{
					acc = Add(acc, base);
					gTable[w][d - 1] = acc;
				}
				for (int i = 0; i < kWinBits; i++)
					base = Double(base);       // base *= 16
			}
			gTableReady = true;
		}
	}   // namespace

	ECPoint Mul(const ECPoint& p, Int k)
	{
		ECPoint r;
		if (p.infinity)
			return r;
		if (k.IsZero())
			return r;

		Int px((Int*)&p.x);
		Int py((Int*)&p.y);
		Normalize(px);
		Normalize(py);

		Jac base;
		Jac acc;
		jacFromAffine(base, px, py);
		jacInfinity(acc);
		const int nb = k.GetBitLength();
		for (int i = nb - 1; i >= 0; i--)
		{
			jacDouble(acc, acc);
			if (k.GetBit(i))
				jacAdd(acc, acc, base);
		}
		jacToAffine(r, acc);
		return r;
	}

	// k*G with a precomputed fixed-base table (4-bit windows): 64 mixed
	// additions and ONE field inversion instead of a full double-and-add.
	ECPoint GetPub(Int k)
	{
		k.Mod(&N);
		if (k.IsZero())
			return ECPoint();
		if (!gTableReady)
			buildGTable();

		Jac acc;
		jacInfinity(acc);
		for (int w = 0; w < kWinCount; w++)
		{
			const int bit = w * kWinBits;
			const uint64_t limb = k.bits64[bit >> 6];
			const unsigned digit = (unsigned)((limb >> (bit & 63)) & 0xFu);
			if (digit)
				jacAddAffine(acc, acc, gTable[w][digit - 1].x, gTable[w][digit - 1].y);
		}
		ECPoint r;
		jacToAffine(r, acc);
		return r;
	}

	bool OnCurve(const ECPoint& p)
	{
		if (p.infinity)
			return false;
		Int x;
		Int y;
		x.Set((Int*)&p.x);
		y.Set((Int*)&p.y);
		Normalize(x);
		Normalize(y);
		if (x.IsGreaterOrEqual(&P))
			return false;

		Int y2;
		y2.ModSquareK1(&y);
		Normalize(y2);

		Int seven((int64_t)7);
		Int x3;
		x3.ModSquareK1(&x);
		Normalize(x3);
		x3.ModMulK1(&x3, &x);
		Normalize(x3);
		x3.ModAdd(&seven);
		Normalize(x3);

		return y2.IsEqual(&x3);
	}

	bool GetY(const Int& x, bool isEven, Int& y)
	{
		Int xx;
		xx.Set((Int*)&x);
		Normalize(xx);
		if (xx.IsGreaterOrEqual(&P))
			return false;

		Int seven((int64_t)7);
		Int rhs;
		rhs.ModSquareK1(&xx);
		Normalize(rhs);
		rhs.ModMulK1(&rhs, &xx);
		Normalize(rhs);
		rhs.ModAdd(&seven);
		Normalize(rhs);

		Int e;
		e.Set(&P);
		e.AddOne();
		e.ShiftR(2);            // (P+1)/4
		Int r(&rhs);
		r.ModExp(&e);
		Normalize(r);

		Int chk;
		chk.ModSquareK1(&r);
		Normalize(chk);
		if (!chk.IsEqual(&rhs))
			return false;

		if (r.IsEven() == isEven)
			y.Set(&r);
		else
		{
			y.Set(&r);
			y.ModNeg();
			Normalize(y);
		}
		return true;
	}
}
