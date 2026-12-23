// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// The .nvse co-save (CosaveNVSE.h).
#include "CosaveNVSE.h"

#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace ess::nvse
{
	namespace
	{
		struct R
		{
			const std::vector<std::uint8_t>& b;
			std::size_t                      o = 0;
			std::uint32_t u32()
			{
				if (b.size() - o < 4) {
					throw std::runtime_error("the .nvse file is cut off at byte " + std::to_string(o));
				}
				std::uint32_t v;
				std::memcpy(&v, &b[o], 4);
				o += 4;
				return v;
			}
			std::uint16_t u16()
			{
				if (b.size() - o < 2) {
					throw std::runtime_error("the .nvse file is cut off at byte " + std::to_string(o));
				}
				std::uint16_t v;
				std::memcpy(&v, &b[o], 2);
				o += 2;
				return v;
			}
		};
		void Put(std::vector<std::uint8_t>& a_out, std::uint32_t v) { a_out.insert(a_out.end(), reinterpret_cast<std::uint8_t*>(&v), reinterpret_cast<std::uint8_t*>(&v) + 4); }
	}

	std::size_t Plugin::size() const
	{
		std::size_t n = 0;
		for (const auto& c : chunks) {
			n += 12 + c.data.size();
		}
		return n;
	}

	Cosave Read(const std::vector<std::uint8_t>& a_file)
	{
		Cosave c;
		R      r{ a_file };
		if (a_file.size() < 20 || std::memcmp(a_file.data(), "NVSE", 4) != 0) {
			throw std::runtime_error("not an NVSE co-save (no 'NVSE' signature)");
		}
		r.o = 4;
		c.formatVersion = r.u32();
		c.nvseVersion = r.u16();
		c.nvseMinor = r.u16();
		c.gameVersion = r.u32();
		const auto plugins = r.u32();
		for (std::uint32_t i = 0; i < plugins; ++i) {
			Plugin p;
			p.opcodeBase = r.u32();
			const auto chunks = r.u32();
			const auto length = r.u32();
			const auto end = r.o + length;
			if (end > a_file.size()) {
				throw std::runtime_error("plugin " + std::to_string(i) + " runs past the end of the .nvse file");
			}
			for (std::uint32_t k = 0; k < chunks; ++k) {
				Chunk ch;
				ch.type = r.u32();
				ch.version = r.u32();
				const auto n = r.u32();
				if (n > end - r.o) {
					throw std::runtime_error("a chunk runs past its plugin's data in the .nvse file");
				}
				ch.data.assign(a_file.begin() + static_cast<std::ptrdiff_t>(r.o), a_file.begin() + static_cast<std::ptrdiff_t>(r.o + n));
				r.o += n;
				p.chunks.push_back(std::move(ch));
			}
			if (r.o != end) {
				throw std::runtime_error("plugin " + std::to_string(i) + "'s chunks do not fill its data in the .nvse file");
			}
			c.plugins.push_back(std::move(p));
		}
		if (r.o != a_file.size()) {
			throw std::runtime_error(std::to_string(a_file.size() - r.o) + " byte(s) after the last plugin in the .nvse file");
		}
		return c;
	}

	std::vector<std::uint8_t> Write(const Cosave& a_c)
	{
		std::vector<std::uint8_t> out = { 'N', 'V', 'S', 'E' };
		Put(out, a_c.formatVersion);
		out.push_back(static_cast<std::uint8_t>(a_c.nvseVersion));
		out.push_back(static_cast<std::uint8_t>(a_c.nvseVersion >> 8));
		out.push_back(static_cast<std::uint8_t>(a_c.nvseMinor));
		out.push_back(static_cast<std::uint8_t>(a_c.nvseMinor >> 8));
		Put(out, a_c.gameVersion);
		Put(out, static_cast<std::uint32_t>(a_c.plugins.size()));
		for (const auto& p : a_c.plugins) {
			Put(out, p.opcodeBase);
			Put(out, static_cast<std::uint32_t>(p.chunks.size()));
			Put(out, static_cast<std::uint32_t>(p.size()));
			for (const auto& ch : p.chunks) {
				Put(out, ch.type);
				Put(out, ch.version);
				Put(out, static_cast<std::uint32_t>(ch.data.size()));
				out.insert(out.end(), ch.data.begin(), ch.data.end());
			}
		}
		return out;
	}

	std::string PluginName(std::uint32_t a_base)
	{
		// GECK wiki, "NVSE Opcode Base" (owner, first and last opcode of its range)
		struct Range
		{
			std::uint32_t from, to;
			const char*   name;
		};
		static const Range kRanges[] = {
			{ 0x1400, 0x1FFF, "NVSE (xNVSE)" }, { 0x2125, 0x212D, "Project Nevada" }, { 0x2132, 0x213F, "lStewieAl's plugins" },
			{ 0x2140, 0x2152, "NX (New Vegas Extender)" }, { 0x21C0, 0x21C8, "MCM" }, { 0x21D0, 0x21DF, "yUI" },
			{ 0x2200, 0x2FFF, "JIP LN NVSE Plugin" }, { 0x3000, 0x301F, "NVR - New Vegas Reloaded" }, { 0x3100, 0x34FF, "JohnnyGuitar NVSE" },
			{ 0x3600, 0x36FF, "anhatthezoo's plugins" }, { 0x37E0, 0x37EF, "carxt's plugins" }, { 0x37F0, 0x37FF, "c6's plugins" },
			{ 0x3800, 0x38FF, "TTW (Tale of Two Wastelands)" }, { 0x3900, 0x3910, "Improved Lighting Shaders" },
			{ 0x3911, 0x3960, "korri123's plugins (kNVSE)" }, { 0x3961, 0x3A66, "SUP NVSE" }, { 0x3C80, 0x3C92, "PostalOUT NVSE Plugin" },
			{ 0x3C93, 0x3D74, "ShowOff NVSE" }, { 0x3DDD, 0x3DEE, "MaggotHATE's plugins" }, { 0x3DEF, 0x3DFE, "Doodlezoid's plugins" },
			{ 0x3E1C, 0x3EA0, "ppNVSE" }, { 0x3FF0, 0x3FFF, "ARESPlugin" }
		};
		for (const auto& r : kRanges) {
			if (a_base >= r.from && a_base <= r.to) {
				return r.name;
			}
		}
		return {};
	}

	std::string TypeText(std::uint32_t a_type)
	{
		char s[5];
		for (int i = 0; i < 4; ++i) {
			s[i] = static_cast<char>((a_type >> (8 * i)) & 0xFF);
		}
		s[4] = 0;
		bool printable = true;
		for (int i = 0; i < 4; ++i) {
			printable = printable && s[i] >= 32 && s[i] < 127;
		}
		if (printable) {
			return std::string("'") + s + "'";
		}
		char h[16];
		std::snprintf(h, sizeof(h), "%08X", a_type);
		return h;
	}
}
