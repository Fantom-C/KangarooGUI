// CPU fallback engine: batch modular inversion (IntGroup) + affine point addition.
#include "Jumper.h"
#include "EC.h"
#include "IntGroup.h"
#include <cstring>
#include <vector>
#include <memory>

namespace
{
	class CpuJumper : public IJumper
	{
	public:
		const char* name() const override { return "CPU (batch inversion)"; }

		bool upload(const KangState* states, int n,
			const uint64_t* jx, const uint64_t* jy, int K, std::string& err) override
		{
			if (n <= 0 || K < 2)
			{
				err = "CPU engine: invalid parameters";
				return false;
			}
			n_ = n;
			K_ = K;
			px_.assign(n, Int());
			py_.assign(n, Int());
			for (int i = 0; i < n; i++)
			{
				memcpy(px_[i].bits64, states[i].x, 32);
				px_[i].bits64[4] = 0;
				memcpy(py_[i].bits64, states[i].y, 32);
				py_[i].bits64[4] = 0;
				secp::Normalize(px_[i]);
				secp::Normalize(py_[i]);
			}
			jx_.assign(K, Int());
			jy_.assign(K, Int());
			for (int i = 0; i < K; i++)
			{
				memcpy(jx_[i].bits64, jx + 4 * i, 32);
				jx_[i].bits64[4] = 0;
				memcpy(jy_[i].bits64, jy + 4 * i, 32);
				jy_[i].bits64[4] = 0;
				secp::Normalize(jx_[i]);
				secp::Normalize(jy_[i]);
			}
			dx_.assign(n, Int());
			bucket_.assign(n, 0);
			group_.reset(new IntGroup(n));
			out_.clear();
			return true;
		}

		bool setTable(const uint32_t* exps, int K, int mode) override
		{
			(void)exps;               // the points already carry the exponents
			tblMode_ = (mode >= 0 && mode <= 7) ? mode : 0;
			tblK_ = K;
			return true;
		}

		bool setScalars(const uint64_t* scal, int K) override
		{
			(void)scal;               // the points already carry the scalars
			(void)K;
			return true;
		}

		const uint64_t* step(int jumps, std::string& err) override
		{
			if (n_ <= 0 || (int)jx_.size() != K_)
			{
				err = "CPU engine: not initialized";
				return nullptr;
			}
			out_.resize((size_t)n_ * jumps * 4);

			for (int j = 0; j < jumps; j++)
			{
				for (int i = 0; i < n_; i++)
				{
					uint32_t b;
					{
						const uint64_t* xa = px_[i].bits64;
						uint32_t lo = (uint32_t)(xa[0] & 0xFFFFFFFFULL);
						if (tblMode_ == 1)
						{
							uint64_t v = xa[0];
							uint32_t z = 64;
							if (v != 0)
							{
								z = 0;
								while ((v & 0x8000000000000000ULL) == 0)
								{
									v <<= 1;
									z++;
								}
							}
							b = (z < (uint32_t)K_) ? z : (uint32_t)(K_ - 1);
						}
						else if (tblMode_ == 2)
						{
							uint64_t h = xa[0] ^ (xa[0] >> 29) ^ (xa[1] * 0x9E3779B97F4A7C15ULL);
							h ^= h >> 33;
							h *= 0xFF51AFD7ED558CCDULL;
							h ^= h >> 29;
							b = (uint32_t)(h % (uint64_t)K_);
						}
						else if (tblMode_ == 3)
						{
							uint32_t half = (uint32_t)(K_ / 2);
							if (half < 1) half = 1;
							b = (lo % half) + ((j & 1) ? half : 0u);
						}
						else if (tblMode_ == 4)
						{
							b = (uint32_t)((xa[0] >> 32) % (uint64_t)K_);
						}
						else if (tblMode_ == 5)
						{
							b = (uint32_t)((xa[0] ^ xa[1] ^ xa[2] ^ xa[3]) % (uint64_t)K_);
						}
						else if (tblMode_ == 6)
						{
							uint64_t c = 0;
							for (int li = 0; li < 4; li++)
								for (uint64_t v = xa[li]; v; v &= v - 1)
									c++;
							b = (uint32_t)(c % (uint64_t)K_);
						}
						else if (tblMode_ == 7)
						{
							uint64_t h = xa[0] * 0x9E3779B97F4A7C15ULL;
							h ^= h >> 32;
							b = (uint32_t)(h % (uint64_t)K_);
						}
						else
						{
							b = lo % (uint32_t)K_;
						}
					}
					bucket_[i] = (int)b;
					dx_[i].ModSub(&jx_[b], &px_[i]);
					if (secp::IsZero(dx_[i]))
					{
						err = "CPU engine: singular jump (P == +/-J)";
						return nullptr;
					}
				}

				group_->Set(dx_.data());
				group_->ModInv();

				for (int i = 0; i < n_; i++)
				{
					int b = bucket_[i];
					Int dy;
					dy.ModSub(&jy_[b], &py_[i]);

					Int s;
					s.ModMulK1(&dy, &dx_[i]);
					secp::Normalize(s);

					Int nx;
					nx.ModSquareK1(&s);
					nx.ModSub(&px_[i]);
					nx.ModSub(&jx_[b]);
					secp::Normalize(nx);

					Int ny;
					ny.ModSub(&px_[i], &nx);
					ny.ModMulK1(&ny, &s);
					ny.ModSub(&py_[i]);
					secp::Normalize(ny);

					px_[i].Set(&nx);
					py_[i].Set(&ny);

					size_t off = ((size_t)i * jumps + j) * 4;
					out_[off + 0] = nx.bits64[0];
					out_[off + 1] = nx.bits64[1];
					out_[off + 2] = nx.bits64[2];
					out_[off + 3] = nx.bits64[3];
				}
			}
			return out_.data();
		}

		bool readStates(KangState* out, int n) override
		{
			if (n != n_)
				return false;
			for (int i = 0; i < n; i++)
			{
				for (int k = 0; k < 4; k++)
				{
					out[i].x[k] = px_[i].bits64[k];
					out[i].y[k] = py_[i].bits64[k];
				}
			}
			return true;
		}

	private:
		int n_ = 0;
		int K_ = 0;
		int tblMode_ = 0;
		int tblK_ = 0;

		std::vector<Int> px_, py_;
		std::vector<Int> jx_, jy_;
		std::vector<Int> dx_;
		std::vector<int> bucket_;
		std::unique_ptr<IntGroup> group_;
		std::vector<uint64_t> out_;
	};
}

IJumper* CreateCpuJumper()
{
	return new CpuJumper();
}
