// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
#include "CellIndex.h"

#include "Save.h"  // DecompressZlib

#include <cmath>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <fstream>
#include <functional>
#include <stdexcept>

namespace ess::cellindex
{
	namespace
	{
		namespace fs = std::filesystem;
		using Bytes = std::vector<std::uint8_t>;

		std::uint16_t U16(const std::uint8_t* p)
		{
			std::uint16_t v;
			std::memcpy(&v, p, 2);
			return v;
		}
		std::uint32_t U32(const std::uint8_t* p)
		{
			std::uint32_t v;
			std::memcpy(&v, p, 4);
			return v;
		}
		void Put32(std::uint8_t* p, std::uint32_t v) { std::memcpy(p, &v, 4); }
		bool Is(const std::uint8_t* p, const char* sig) { return std::memcmp(p, sig, 4) == 0; }

		struct Sub
		{
			char  sig[4];
			Bytes data;
		};
		std::vector<Sub> Subs(const Bytes& f)
		{
			std::vector<Sub> out;
			std::size_t      p = 0;
			std::uint32_t    big = 0;
			while (p + 6 <= f.size()) {
				Sub s;
				std::memcpy(s.sig, f.data() + p, 4);
				std::size_t len = U16(f.data() + p + 4);
				p += 6;
				if (std::memcmp(s.sig, "XXXX", 4) == 0) {
					big = U32(f.data() + p);
					p += len;
					continue;
				}
				if (big) {
					len = big;
					big = 0;
				}
				if (p + len > f.size()) {
					throw std::runtime_error("broken record fields");
				}
				s.data.assign(f.begin() + static_cast<std::ptrdiff_t>(p), f.begin() + static_cast<std::ptrdiff_t>(p + len));
				out.push_back(std::move(s));
				p += len;
			}
			return out;
		}
		Bytes Join(const std::vector<Sub>& a_subs)
		{
			Bytes out;
			for (const auto& s : a_subs) {
				if (s.data.size() > 0xFFFF) {
					const std::uint8_t x[10] = { 'X', 'X', 'X', 'X', 4, 0, 0, 0, 0, 0 };
					out.insert(out.end(), x, x + 6);
					std::uint8_t n[4];
					Put32(n, static_cast<std::uint32_t>(s.data.size()));
					out.insert(out.end(), n, n + 4);
					out.insert(out.end(), s.sig, s.sig + 4);
					out.push_back(0);
					out.push_back(0);
				} else {
					out.insert(out.end(), s.sig, s.sig + 4);
					out.push_back(static_cast<std::uint8_t>(s.data.size() & 0xFF));
					out.push_back(static_cast<std::uint8_t>(s.data.size() >> 8));
				}
				out.insert(out.end(), s.data.begin(), s.data.end());
			}
			return out;
		}
		Bytes Fields(const Bytes& d, std::size_t at)
		{
			const auto size = U32(d.data() + at + 4);
			const auto flags = U32(d.data() + at + 8);
			const auto* data = d.data() + at + 24;
			if (at + 24 + size > d.size()) {
				throw std::runtime_error("record runs past the end of the file");
			}
			if (flags & 0x40000) {
				if (size < 4) {
					throw std::runtime_error("broken compressed record");
				}
				return DecompressZlib(data + 4, size - 4, U32(data));
			}
			return Bytes(data, data + size);
		}
		const Sub* Find(const std::vector<Sub>& s, const char* sig)
		{
			for (const auto& x : s) {
				if (std::memcmp(x.sig, sig, 4) == 0) {
					return &x;
				}
			}
			return nullptr;
		}

		// One worldspace's index as it should be: entry -> offset of its cell from the WRLD record (0: no cell)
		struct Wanted
		{
			std::size_t                wrld = 0;  // position of the WRLD record in d
			std::string                name;
			std::vector<std::uint32_t> have, want;
			std::size_t                cells = 0;
		};

		// d holds the worldspace top group from a_group (and whatever surrounds it: positions are only compared
		// with each other). Every WRLD with an OFST field and a grid (NAM0/NAM9).
		std::vector<Wanted> Work(const Bytes& d, std::size_t a_group)
		{
			std::vector<Wanted> out;
			const auto          end = a_group + U32(d.data() + a_group + 4);
			Wanted*             cur = nullptr;
			int                 minX = 0, minY = 0, width = 0;
			for (std::size_t p = a_group + 24; p + 24 <= end;) {
				const auto size = U32(d.data() + p + 4);
				if (Is(d.data() + p, "WRLD")) {
					cur = nullptr;
					const auto s = Subs(Fields(d, p));
					const auto* ofst = Find(s, "OFST");
					const auto* n0 = Find(s, "NAM0");
					const auto* n9 = Find(s, "NAM9");
					if (ofst && n0 && n9 && n0->data.size() >= 8 && n9->data.size() >= 8) {
						float x0, y0, x9;
						std::memcpy(&x0, n0->data.data(), 4);
						std::memcpy(&y0, n0->data.data() + 4, 4);
						std::memcpy(&x9, n9->data.data(), 4);
						minX = static_cast<int>(std::floor(x0 / 4096.0f));
						minY = static_cast<int>(std::floor(y0 / 4096.0f));
						width = static_cast<int>(std::floor(x9 / 4096.0f)) - minX + 1;
						Wanted w;
						w.wrld = p;
						if (const auto* e = Find(s, "EDID")) {
							w.name.assign(reinterpret_cast<const char*>(e->data.data()), strnlen(reinterpret_cast<const char*>(e->data.data()), e->data.size()));
						}
						w.have.resize(ofst->data.size() / 4);
						for (std::size_t i = 0; i < w.have.size(); ++i) {
							w.have[i] = U32(ofst->data.data() + i * 4);
						}
						w.want.assign(w.have.size(), 0);
						out.push_back(std::move(w));
						cur = width > 0 ? &out.back() : nullptr;
					}
					p += 24 + size;
					continue;
				}
				if (Is(d.data() + p, "GRUP")) {
					// the world's children: its cells sit in exterior sub-block groups (type 5); the persistent cell
					// directly in the children group is not in the index
					if (cur && U32(d.data() + p + 12) == 1) {
						std::function<void(std::size_t, std::size_t, std::uint32_t)> walk = [&](std::size_t q, std::size_t qend, std::uint32_t type) {
							while (q + 24 <= qend) {
								const auto sz = U32(d.data() + q + 4);
								if (Is(d.data() + q, "GRUP")) {
									if (sz < 24) {
										throw std::runtime_error("broken group");
									}
									walk(q + 24, q + sz, U32(d.data() + q + 12));
									q += sz;
									continue;
								}
								if (type == 5 && Is(d.data() + q, "CELL")) {
									const auto s = Subs(Fields(d, q));
									if (const auto* c = Find(s, "XCLC"); c && c->data.size() >= 8) {
										std::int32_t x, y;
										std::memcpy(&x, c->data.data(), 4);
										std::memcpy(&y, c->data.data() + 4, 4);
										const long long i = static_cast<long long>(y - minY) * width + (x - minX);
										if (x >= minX && x - minX < width && i >= 0 && static_cast<std::size_t>(i) < cur->want.size()) {
											cur->want[static_cast<std::size_t>(i)] = static_cast<std::uint32_t>(q - cur->wrld);
											++cur->cells;
										}
									}
								}
								q += 24 + sz;
							}
						};
						walk(p + 24, p + size, 1);
					}
					p += size;
					continue;
				}
				p += 24 + size;
			}
			return out;
		}

		// the top group holding the worldspaces, or 0
		std::size_t WorldGroup(const Bytes& d)
		{
			if (d.size() < 24 || !Is(d.data(), "TES4")) {
				throw std::runtime_error("not a plugin");
			}
			for (std::size_t p = 24 + U32(d.data() + 4); p + 24 <= d.size();) {
				if (!Is(d.data() + p, "GRUP")) {
					throw std::runtime_error("broken top group");
				}
				if (Is(d.data() + p + 8, "WRLD") && U32(d.data() + p + 12) == 0) {
					return p;
				}
				p += U32(d.data() + p + 4);
			}
			return 0;
		}
	}

	std::size_t Check::wrong() const
	{
		std::size_t n = 0;
		for (const auto& w : worlds) {
			n += w.wrong;
		}
		return n;
	}

	Check CheckPlugin(const fs::path& a_plugin)
	{
		Check r;
		try {
			std::ifstream f(a_plugin, std::ios::binary);
			if (!f) {
				throw std::runtime_error("could not open it");
			}
			// only the header record and the worldspace group are read: the top groups are skipped by their sizes
			std::uint8_t h[24];
			if (!f.read(reinterpret_cast<char*>(h), 24) || !Is(h, "TES4")) {
				throw std::runtime_error("not a plugin");
			}
			std::uint64_t pos = 24 + U32(h + 4);
			Bytes         d;
			while (true) {
				f.seekg(static_cast<std::streamoff>(pos));
				std::uint8_t g[24];
				if (!f.read(reinterpret_cast<char*>(g), 24)) {
					break;
				}
				if (!Is(g, "GRUP") || U32(g + 4) < 24) {
					throw std::runtime_error("broken top group");
				}
				if (Is(g + 8, "WRLD")) {
					d.assign(g, g + 24);
					d.resize(U32(g + 4));
					if (!f.read(reinterpret_cast<char*>(d.data() + 24), static_cast<std::streamsize>(d.size() - 24))) {
						throw std::runtime_error("the worldspace group runs past the end of the file");
					}
					break;
				}
				pos += U32(g + 4);
			}
			if (!d.empty()) {
				for (const auto& w : Work(d, 0)) {
					World out{ w.name, w.cells, 0 };
					for (std::size_t i = 0; i < w.have.size(); ++i) {
						out.wrong += w.have[i] != w.want[i] ? 1 : 0;
					}
					r.worlds.push_back(std::move(out));
				}
			}
			r.ok = true;
		} catch (const std::exception& e) {
			r.error = e.what();
		}
		return r;
	}

	Repair RepairPlugin(const fs::path& a_plugin)
	{
		Repair r;
		const auto name = a_plugin.filename().string();
		try {
			Bytes d;
			{
				std::ifstream f(a_plugin, std::ios::binary);
				d.assign(std::istreambuf_iterator<char>(f), {});
			}
			const auto g = WorldGroup(d);
			if (!g) {
				r.ok = true;
				r.message = name + " has no worldspaces: nothing to repair.";
				return r;
			}
			// 1) each WRLD with a cell index: stored uncompressed, without CLSZ (sizes known from here on)
			Bytes       out(d.begin(), d.begin() + static_cast<std::ptrdiff_t>(g));
			const auto  gEnd = g + U32(d.data() + g + 4);
			out.insert(out.end(), d.begin() + static_cast<std::ptrdiff_t>(g), d.begin() + static_cast<std::ptrdiff_t>(g + 24));
			for (std::size_t p = g + 24; p < gEnd;) {
				const auto size = U32(d.data() + p + 4);
				if (Is(d.data() + p, "WRLD")) {
					auto s = Subs(Fields(d, p));
					if (Find(s, "OFST") && Find(s, "NAM0") && Find(s, "NAM9")) {
						std::vector<Sub> keep;
						for (auto& x : s) {
							if (std::memcmp(x.sig, "CLSZ", 4) != 0) {
								keep.push_back(std::move(x));
							}
						}
						const auto fields = Join(keep);
						const auto at = out.size();
						out.insert(out.end(), d.begin() + static_cast<std::ptrdiff_t>(p), d.begin() + static_cast<std::ptrdiff_t>(p + 24));
						Put32(out.data() + at + 4, static_cast<std::uint32_t>(fields.size()));
						Put32(out.data() + at + 8, U32(out.data() + at + 8) & ~0x40000u);
						out.insert(out.end(), fields.begin(), fields.end());
						p += 24 + size;
						continue;
					}
				}
				const auto len = Is(d.data() + p, "GRUP") ? size : 24 + size;
				out.insert(out.end(), d.begin() + static_cast<std::ptrdiff_t>(p), d.begin() + static_cast<std::ptrdiff_t>(p + len));
				p += len;
			}
			const auto newGroupSize = out.size() - g;
			out.insert(out.end(), d.begin() + static_cast<std::ptrdiff_t>(gEnd), d.end());
			Put32(out.data() + g + 4, static_cast<std::uint32_t>(newGroupSize));

			// 2) the index as it should be, written into the OFST fields (same length: in place)
			auto work = Work(out, g);
			for (auto& w : work) {
				std::size_t wrong = 0;
				for (std::size_t i = 0; i < w.have.size(); ++i) {
					wrong += w.have[i] != w.want[i] ? 1 : 0;
				}
				r.fixed += wrong;
				// find the OFST field's data in the (uncompressed) WRLD record
				const auto size = U32(out.data() + w.wrld + 4);
				std::size_t q = w.wrld + 24, qend = q + size;
				std::uint32_t big = 0;
				while (q + 6 <= qend) {
					std::size_t len = U16(out.data() + q + 4);
					if (Is(out.data() + q, "XXXX")) {
						big = U32(out.data() + q + 6);
						q += 6 + len;
						continue;
					}
					if (big) {
						len = big;
						big = 0;
					}
					if (Is(out.data() + q, "OFST")) {
						for (std::size_t i = 0; i < w.want.size() && i * 4 + 4 <= len; ++i) {
							Put32(out.data() + q + 6 + i * 4, w.want[i]);
						}
						break;
					}
					q += 6 + len;
				}
			}
			// 3) check it before it replaces the plugin: every entry now lands on its cell
			for (const auto& w : Work(out, g)) {
				for (std::size_t i = 0; i < w.have.size(); ++i) {
					if (w.have[i] != w.want[i]) {
						throw std::runtime_error("the rebuilt index did not check out");
					}
				}
			}
			if (out == d) {
				r.ok = true;
				r.message = "The cell index of " + name + " is right: nothing to repair.";
				return r;
			}

			const auto now = std::time(nullptr);
			char       stamp[32];
			std::tm    tm{};
#ifdef _WIN32
			localtime_s(&tm, &now);
#else
			localtime_r(&now, &tm);
#endif
			std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tm);
			std::error_code ec;
			for (int n = 1;; ++n) {
				r.backup = a_plugin;
				r.backup += std::string(".") + stamp + (n > 1 ? "-" + std::to_string(n) : std::string()) + ".resaverpp.bak";
				if (!fs::exists(r.backup, ec)) {
					break;
				}
			}
			fs::copy_file(a_plugin, r.backup, fs::copy_options::none, ec);
			if (ec) {
				r.backup.clear();
				r.message = "Could not back up " + name + ": " + ec.message() + ". The plugin was not changed.";
				return r;
			}
			auto tmp = a_plugin;
			tmp += ".resaverpp.tmp";
			{
				std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
				f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
				if (!f) {
					fs::remove(tmp, ec);
					r.message = "Could not write " + tmp.string() + ". The plugin was not changed.";
					return r;
				}
			}
			fs::rename(tmp, a_plugin, ec);
			if (ec) {
				fs::remove(tmp, ec);
				r.message = "Could not replace " + name + " (is the game, the Creation Kit or xEdit using it?). The plugin was not changed.";
				return r;
			}
			r.ok = true;
			r.message = "Repaired the cell index of " + name + ": " + std::to_string(r.fixed) + " entr" + (r.fixed == 1 ? "y" : "ies") +
			            " fixed (original kept as " + r.backup.filename().string() + ").";
		} catch (const std::exception& e) {
			r.message = "Could not repair " + name + ": " + e.what() + ". The plugin was not changed.";
		}
		return r;
	}
}
