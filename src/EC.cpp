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

	ECPoint Mul(const ECPoint& p, Int k)
	{
		ECPoint r;
		if (p.infinity)
			return r;
		if (k.IsZero())
			return r;

		ECPoint base(p);
		int nb = k.GetBitLength();
		for (int i = 0; i < nb; i++)
		{
			if (k.GetBit(i))
				r = Add(r, base);
			if (i + 1 < nb)
				base = Double(base);
		}
		return r;
	}

	ECPoint GetPub(Int k)
	{
		k.Mod(&N);
		return Mul(G, k);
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
