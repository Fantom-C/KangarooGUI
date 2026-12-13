// CPU fallback engine: batch modular inversion (IntGroup) + affine point addition.
#include "Jumper.h"
#include "EC.h"
#include "IntGroup.h"
#include <cstring>
#include <vector>
#include <memory>
#include <thread>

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
			out_.clear();
			hist_.assign((size_t)n * 4, 0);
			histCnt_.assign((size_t)n, 0);
			for (int i = 0; i < n; i++)
			{
				hist_[(size_t)i * 4] = px_[(size_t)i].bits64[0];
				histCnt_[(size_t)i] = 1;
			}
			threads_ = (int)std::thread::hardware_concurrency();
			if (threads_ < 1) threads_ = 1;
			if (threads_ > n) threads_ = n;
			dx_.assign((size_t)threads_, {});
			bucket_.assign((size_t)threads_, {});
			down_.assign((size_t)threads_, {});
			grp_.clear();
			grp_.resize((size_t)threads_);
			grpSize_.assign((size_t)threads_, 0);
			return true;
		}

		bool setTable(const uint32_t* exps, int K, int mode) override
		{
			(void)exps;               // the points already carry the exponents
			tblMode_ = (mode >= 0 && mode <= 30) ? mode : 0;
			tblK_ = K;
			return true;
		}

		bool setScalars(const uint64_t* scal, int K) override
		{
			(void)scal;               // the points already carry the scalars
			(void)K;
			return true;
		}

		bool setDirection(int mode) override
		{
			if (mode < 0 || mode > 3)
				return false;
			dirMode_ = mode;
			return true;
		}

		bool setDownTable(const uint64_t* jx, const uint64_t* jy, int K) override
		{
			if (!jx || !jy || K < 2 || K > 256)
				return false;
			jx2_.assign((size_t)K, Int());
			jy2_.assign((size_t)K, Int());
			for (int i = 0; i < K; i++)
			{
				memcpy(jx2_[(size_t)i].bits64, jx + 4 * i, 32);
				jx2_[(size_t)i].bits64[4] = 0;
				memcpy(jy2_[(size_t)i].bits64, jy + 4 * i, 32);
				jy2_[(size_t)i].bits64[4] = 0;
				secp::Normalize(jx2_[(size_t)i]);
				secp::Normalize(jy2_[(size_t)i]);
			}
			return true;
		}

		bool setEscape(const uint64_t* jx, const uint64_t* jy, const uint64_t* scal) override
		{
			(void)scal;               // the host adds it to the track itself
			if (!jx || !jy)
				return false;
			memcpy(esx_.bits64, jx, 32);
			esx_.bits64[4] = 0;
			memcpy(esy_.bits64, jy, 32);
			esy_.bits64[4] = 0;
			secp::Normalize(esx_);
			secp::Normalize(esy_);
			hasEsc_ = true;
			return true;
		}

		const uint8_t* stepEscape() const override
		{
			return escFlags_.empty() ? nullptr : escFlags_.data();
		}

		const uint64_t* step(int jumps, std::string& err) override
		{
			if (n_ <= 0 || (int)jx_.size() != K_)
			{
				err = "CPU engine: not initialized";
				return nullptr;
			}
			out_.resize((size_t)n_ * jumps * 8);   // x and y after every jump
			escFlags_.assign((size_t)n_ * (size_t)jumps, 0);
			const int T = threads_;
			if (T <= 1 || n_ < 64)
				return stepRange(0, 0, n_, jumps, err) ? out_.data() : nullptr;

			std::vector<std::string> errs((size_t)T);
			std::vector<int> ok((size_t)T, 1);
			std::vector<std::thread> th;
			const int per = n_ / T;
			int from = 0;
			for (int t = 0; t < T; t++)
			{
				const int to = (t + 1 == T) ? n_ : from + per;
				th.emplace_back([this, t, from, to, jumps, &errs, &ok]
				{
					ok[(size_t)t] = stepRange(t, from, to, jumps, errs[(size_t)t]) ? 1 : 0;
				});
				from = to;
			}
			for (auto& x : th)
				x.join();
			for (int t = 0; t < T; t++)
				if (!ok[(size_t)t])
				{
					err = errs[(size_t)t];
					return nullptr;
				}
			return out_.data();
		}

		// Jumps for the kangaroos [i0, i1): one batch inversion per step.
		bool stepRange(int t, int i0, int i1, int jumps, std::string& err)
		{
			const int cnt = i1 - i0;
			// persistent per-thread scratch: no allocation churn between chunks
			if ((int)dx_[t].size() < cnt)
				dx_[t].resize((size_t)cnt);
			if ((int)bucket_[t].size() < cnt)
				bucket_[t].resize((size_t)cnt);
			if ((int)down_[t].size() < cnt)
				down_[t].resize((size_t)cnt);
			if (grpSize_[t] != cnt)
			{
				grp_[t].reset(new IntGroup(cnt));
				grpSize_[t] = cnt;
			}
			Int* dx = dx_[t].data();
			int* bucket = bucket_[t].data();
			char* downv = down_[t].data();
			IntGroup& grp = *grp_[t];
			for (int j = 0; j < jumps; j++)
			{
				for (int ii = 0; ii < cnt; ii++)
				{
					const int i = i0 + ii;
					uint32_t b;
					{
						const uint64_t* xa = px_[i].bits64;
						uint32_t lo = (uint32_t)(xa[0] & 0xFFFFFFFFULL);
						if (tblMode_ >= 8)          // per-word rules (8..30)
						{
							auto wordOf = [](const uint64_t* w, int k) -> uint32_t
							{ return (uint32_t)(w[k >> 1] >> ((k & 1) * 32)); };
							if (tblMode_ < 16)      // clz x[w], 32 bits
							{
								uint32_t v = wordOf(xa, tblMode_ - 8);
								uint32_t z = 32;
								if (v)
								{
									z = 0;
									while (!(v & 0x80000000u))
									{
										v <<= 1;
										z++;
									}
								}
								b = (z < (uint32_t)K_) ? z : (uint32_t)(K_ - 1);
							}
							else if (tblMode_ < 23) // clz x[w][w+1], 64 bits
							{
								const int k = tblMode_ - 16;
								uint64_t v = (uint64_t)wordOf(xa, k) |
									((uint64_t)wordOf(xa, k + 1) << 32);
								uint32_t z = 64;
								if (v)
								{
									z = 0;
									while (!(v & 0x8000000000000000ULL))
									{
										v <<= 1;
										z++;
									}
								}
								b = (z < (uint32_t)K_) ? z : (uint32_t)(K_ - 1);
							}
							else                    // x[w] mod K
								b = wordOf(xa, tblMode_ - 23) % (uint32_t)K_;
						}
						else if (tblMode_ == 1)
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
					bucket[ii] = (int)b;
					// direction of this jump: up (J) or down (the down table, which
					// already holds -(J) or -(J + G) - see Solver::buildDownTable)
					const bool dn = !jx2_.empty() && JumpDown(dirMode_, py_[i].bits64);
					downv[ii] = dn ? 1 : 0;
					dx[ii].ModSub(dn ? &jx2_[b] : &jx_[b], &px_[i]);
					if (secp::IsZero(dx[ii]))
					{
						err = "CPU engine: singular jump (P == +/-J)";
						return false;
					}
				}

				grp.Set(dx);
				grp.ModInv();

				for (int ii = 0; ii < cnt; ii++)
				{
					const int i = i0 + ii;
					int b = bucket[ii];
					// the down table already holds the point to add, so the same
					// formulas serve both directions
					const Int& JX = downv[ii] ? jx2_[b] : jx_[b];
					const Int& JY = downv[ii] ? jy2_[b] : jy_[b];
					Int dy;
					dy.ModSub((Int*)&JY, &py_[i]);

					Int s;
					s.ModMulK1(&dy, &dx[ii]);
					secp::Normalize(s);

					Int nx;
					nx.ModSquareK1(&s);
					nx.ModSub(&px_[i]);
					nx.ModSub((Int*)&JX);
					secp::Normalize(nx);

					Int ny;
					ny.ModSub(&px_[i], &nx);
					ny.ModMulK1(&ny, &s);
					ny.ModSub(&py_[i]);
					secp::Normalize(ny);

					// RCKangaroo-style loop handling: if the new point repeats one of
					// the last 4 points, append one huge escape jump (rare, so the
					// extra inverse is cheap)
					if (hasEsc_)
					{
						const size_t hb = (size_t)i * 4;
						bool cyc = false;
						for (int q = 0; q < 4 && q < histCnt_[(size_t)i]; q++)
							if (hist_[hb + (size_t)q] == nx.bits64[0])
							{
								cyc = true;
								break;
							}
						if (cyc)
						{
							Int dx2;
							dx2.ModSub(&esx_, &nx);
							if (!secp::IsZero(dx2))
							{
								Int dy2;
								dy2.ModSub(&esy_, &ny);
								Int s2;
								s2.ModMulK1(&dy2, &dx2);
								secp::Normalize(s2);
								Int ex2;
								ex2.ModSquareK1(&s2);
								ex2.ModSub(&nx);
								ex2.ModSub(&esx_);
								secp::Normalize(ex2);
								Int ey2;
								ey2.ModSub(&nx, &ex2);
								ey2.ModMulK1(&ey2, &s2);
								ey2.ModSub(&ny);
								secp::Normalize(ey2);
								nx.Set(&ex2);
								ny.Set(&ey2);
								escFlags_[(size_t)(i * jumps + j)] = 1;
							}
						}
						for (int q = 3; q > 0; q--)
							hist_[hb + (size_t)q] = hist_[hb + (size_t)q - 1];
						hist_[hb] = nx.bits64[0];
						if (histCnt_[(size_t)i] < 4)
							histCnt_[(size_t)i]++;
					}

					px_[i].Set(&nx);
					py_[i].Set(&ny);

					size_t off = ((size_t)i * jumps + j) * 8;
					out_[off + 0] = nx.bits64[0];
					out_[off + 1] = nx.bits64[1];
					out_[off + 2] = nx.bits64[2];
					out_[off + 3] = nx.bits64[3];
					out_[off + 4] = ny.bits64[0];
					out_[off + 5] = ny.bits64[1];
					out_[off + 6] = ny.bits64[2];
					out_[off + 7] = ny.bits64[3];
				}
			}
			return true;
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
		int dirMode_ = 0;          // 0/1 = up/down, 2/3 = by the parity of y
		int threads_ = 1;          // CPU worker threads (std::thread), set in upload()
		// per-thread scratch (kept between calls: no allocation churn)
		std::vector<std::vector<Int>> dx_;
		std::vector<std::vector<int>> bucket_;
		std::vector<std::vector<char>> down_;
		std::vector<std::unique_ptr<IntGroup>> grp_;
		std::vector<int> grpSize_;

		std::vector<Int> px_, py_;
		std::vector<Int> jx_, jy_;
		std::vector<Int> jx2_, jy2_;   // down points (empty = no per-point direction)
		Int esx_, esy_;                // escape point (cycle breaking)
		bool hasEsc_ = false;
		std::vector<uint64_t> hist_;   // x[0] of the last 4 points (cycle detect)
		std::vector<int> histCnt_;
		std::vector<uint8_t> escFlags_;  // per jump: 1 = escape jump appended
		std::vector<uint64_t> out_;
	};
}

IJumper* CreateCpuJumper()
{
	return new CpuJumper();
}
