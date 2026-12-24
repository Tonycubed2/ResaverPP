// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Fallout New Vegas change form data: see ChangeFormFNV.h for the sources and what is checked.
#include "ChangeFormFNV.h"

#include <cstring>
#include <stdexcept>

namespace ess::fnv
{
	namespace
	{
		struct Bad : std::runtime_error
		{
			using std::runtime_error::runtime_error;
		};

		struct Pipe
		{
			const std::uint8_t* b;
			std::size_t         n, o = 0;

			std::size_t left() const { return n - o; }
			const std::uint8_t* take(std::size_t a_n)
			{
				if (left() < a_n) {
					throw Bad("needs " + std::to_string(a_n) + " bytes at " + std::to_string(o) + ", " + std::to_string(left()) + " left");
				}
				const auto* r = b + o;
				o += a_n;
				return r;
			}
			void bar()
			{
				if (*take(1) != '|') {
					throw Bad("no '|' at " + std::to_string(o - 1));
				}
			}
			const std::uint8_t* by(std::size_t a_n)
			{
				const auto* r = take(a_n);
				bar();
				return r;
			}
			std::uint8_t  u8() { return *by(1); }
			std::uint16_t u16()
			{
				std::uint16_t v;
				std::memcpy(&v, by(2), 2);
				return v;
			}
			std::uint32_t u32()
			{
				std::uint32_t v;
				std::memcpy(&v, by(4), 4);
				return v;
			}
			float f32()
			{
				float v;
				std::memcpy(&v, by(4), 4);
				return v;
			}
			std::uint32_t ref()
			{
				const auto* p = by(3);
				return std::uint32_t(p[0]) << 16 | std::uint32_t(p[1]) << 8 | p[2];
			}
			std::uint32_t vs()
			{
				if (!left()) {
					throw Bad("vsval: no bytes left");
				}
				std::uint32_t v = 0;
				switch (b[o] & 3) {
				case 0: v = *take(1); break;
				case 1: { std::uint16_t w; std::memcpy(&w, take(2), 2); v = w; } break;
				case 2: std::memcpy(&v, take(4), 4); break;
				default: throw Bad("vsval: size code 3");
				}
				bar();
				return v >> 2;
			}
			std::string wstr()
			{
				const auto k = u16();
				if (!k) {
					return {};
				}
				const auto* p = by(k);
				return std::string(reinterpret_cast<const char*>(p), k);
			}
			void skip(std::initializer_list<int> a_sizes)
			{
				for (int s : a_sizes) {
					by(static_cast<std::size_t>(s));
				}
			}
			void skipN(int a_size, int a_times)
			{
				for (int i = 0; i < a_times; ++i) {
					by(static_cast<std::size_t>(a_size));
				}
			}
			template <class F>
			std::uint32_t cnt(F&& a_f)
			{
				const auto k = vs();
				if (k > left()) {
					throw Bad("count " + std::to_string(k) + " does not fit");
				}
				for (std::uint32_t i = 0; i < k; ++i) {
					a_f();
				}
				return k;
			}
			void refs() { cnt([&] { ref(); }); }
		};

		constexpr std::uint32_t kRefrExtra = 0xA4021C40, kActorExtra = 0xA4061840;

		struct Dec
		{
			Pipe&        p;
			std::uint8_t ver;
			Data&        d;

			void scriptLocals()
			{
				p.cnt([&] {
					if (p.u32() & 0x80000000) {
						d.scriptRefAt.push_back(p.o);  // (124) a variable holding a form: its 3 bytes
						p.ref();
					} else {
						p.by(8);
					}
				});
				if (p.u8()) {
					p.by(8);
				}
				if (ver > 0x14) {
					p.u8();
				}
			}

			void actorBase(std::uint32_t f, bool npc, bool top)
			{
				if (f & 1) {
					const auto v = p.u32();
					if (top) {
						d.hasFormFlags = true;
						d.formFlags = v;
					}
				}
				if (f & 2) {
					if (top) {
						d.hasBaseData = true;
						d.baseDataAt = p.o;
					}
					p.by(24);
				}
				if (f & 0x10) {
					p.refs();
					p.refs();
				}
				if (f & 4) {
					if (top) {
						d.hasAttributes = true;
						d.attributesAt = p.o;
					}
					p.by(7);
				}
				if (f & 8) {
					p.by(20);
				}
				if (f & 0x20) {
					auto s = p.wstr();
					if (top) {
						d.name = std::move(s);
					}
				}
				if (npc) {
					if (f & 0x200) {
						if (top) {
							d.hasSkills = true;
							d.skillsAt = p.o;
						}
						p.by(28);
					}
					if (f & 0x400) {
						p.ref();
					}
					if (f & 0x2000000) {
						p.ref();
						p.ref();
					}
					if (f & 0x800) {
						// face: the FaceGen coefficients (geometry symmetric 50, asymmetric 30, texture symmetric 50)
						p.u8();
						p.skipN(4, 130);
						p.ref();
						p.ref();
						p.skip({ 4, 4 });
						p.refs();
					}
					if (f & 0x1000000) {
						p.u8();
					}
				} else if (f & 0x200) {
					p.u8();
					p.u8();
					p.u8();
				}
			}

			void pathingLocation()
			{
				p.by(12);
				p.ref();
				p.ref();
				p.ref();
				p.skip({ 4, 2, 1, 1 });
			}
			void avoidNode()
			{
				const auto k = p.u8();
				p.skip({ 4, 4, 12 });
				if (k == 1) {
					p.by(12);
				}
			}
			void pathingRequest(std::uint8_t a_kind)
			{
				pathingLocation();
				pathingLocation();
				p.skip({ 4, 4, 4, 4, 4, 4, 4, 1, 1, 1, 1, 1, 1, 1, 4, 1, 1, 12, 1, 1, 1, 4, 1, 1 });
				p.cnt([&] { avoidNode(); });
				switch (a_kind) {
				case 0:
				case 1: break;
				case 2:
				case 7: p.skip({ 4, 4 }); break;
				case 3: p.skip({ 4 }); break;
				case 4: pathingLocation(); p.skip({ 4 }); break;
				case 5: p.cnt([&] { p.by(12); }); p.skip({ 4, 12, 4 }); break;
				case 6: p.skip({ 4, 4 }); p.ref(); break;
				case 8:
					p.skip({ 4, 4, 4, 4, 4, 4, 12, 12, 1 });
					p.cnt([&] { p.u32(); });
					p.cnt([&] { p.by(12); });
					break;
				default: throw Bad("pathing request type " + std::to_string(a_kind));
				}
			}
			void pathingSolution()
			{
				p.skip({ 1, 4, 4 });
				p.cnt([&] {
					p.u32();
					p.ref();
					pathingLocation();
				});
				p.cnt([&] {
					p.skip({ 4, 12 });
					p.ref();
					pathingLocation();
				});
				p.cnt([&] { avoidNode(); });
				p.refs();
			}
			void detailedPathHandler()
			{
				p.skipN(12, 5);
				p.skipN(4, 26);
				p.skipN(1, 9);
				p.skip({ 4, 12, 4 });
				p.ref();
				p.refs();
			}
			void actorPackageData(std::uint8_t a_kind)
			{
				switch (a_kind) {
				case 2: p.ref(); p.refs(); break;
				case 12:
					p.skip({ 4, 4, 4, 4, 4, 4, 4, 4, 1, 1, 1, 1, 4, 1, 4, 4, 4, 4, 4, 6 });
					p.ref();
					p.ref();
					p.ref();
					p.cnt([&] {
						p.skip({ 4, 4, 4 });
						p.ref();
					});
					break;
				case 13: p.skip({ 4, 4, 4, 1, 1, 4 }); p.ref(); p.refs(); break;
				case 14: p.skip({ 4, 4, 4 }); p.ref(); break;
				case 16: break;
				default: throw Bad("actor package data type " + std::to_string(a_kind));
				}
			}
			void packageLocation()
			{
				const auto k = static_cast<std::int8_t>(p.u8());
				p.u32();
				if (k >= 0 && k < 5) {
					p.ref();
				} else if (k == 5) {
					p.u32();
				}
			}
			void packageTarget()
			{
				const auto k = p.u8();
				p.skip({ 4, 4 });
				if (k < 2) {
					p.ref();
				} else if (k == 2) {
					p.u32();
				}
			}
			void packageData(std::uint8_t t)
			{
				auto opt = [&] {
					if (p.u8()) {
						packageLocation();
					}
				};
				switch (t) {
				case 3:
				case 8:
				case 9: opt(); break;
				case 1:
				case 2: p.u32(); opt(); break;
				case 13: p.skip({ 1, 1 }); break;
				case 15:
				case 28: p.skip({ 4, 1, 1, 1, 4, 1, 4 }); p.ref(); opt(); break;
				case 16:
					p.skip({ 1, 1, 1, 1, 1, 1, 2, 2, 2, 4, 4 });
					p.ref();
					if (p.u8()) {
						packageTarget();
					}
					opt();
					break;
				default: break;
				}
			}
			void tesPackage(std::uint8_t t)
			{
				p.by(12);
				const auto parts = p.u8();
				if (parts & 1) {
					packageLocation();
				}
				if (parts & 2) {
					packageTarget();
				}
				if (parts & 4) {
					packageData(t);
				}
				p.u32();
			}
			void dialogue()
			{
				p.cnt([&] {
					p.wstr();
					p.wstr();
					p.skip({ 4, 4, 1 });
					p.ref();
					p.ref();
					p.ref();
				});
				p.u16();
				for (int i = 0; i < 4; ++i) {
					p.ref();
				}
			}
			void timer() { p.skip({ 4, 4 }); }
			void coverLocation()
			{
				pathingLocation();
				p.skip({ 12, 12, 12, 1, 1, 1, 1, 1, 1, 1 });
			}
			void locationRef()
			{
				p.by(12);
				p.ref();
			}
			void combatTargetCover()
			{
				p.skip({ 1, 1, 1, 4, 12 });
				coverLocation();
				p.skip({ 4, 4 });
				p.skipN(1, 6);
			}
			void combatSearch()
			{
				p.skip({ 12, 12, 4, 1, 4, 4, 4 });
				p.cnt([&] { coverLocation(); });
			}
			void combatState()
			{
				p.skip({ 1, 4 });
				for (int i = 0; i < 6; ++i) {
					p.ref();
				}
				p.refs();
				p.ref();
				p.skipN(4, 13);
				p.skipN(1, 8);
				p.ref();
				p.skip({ 4, 4, 12, 4, 1, 1, 4, 4, 4, 4, 1 });
				p.ref();
				p.skipN(4, 5);
				timer();
				timer();
				p.skip({ 4 });
				timer();
				p.skip({ 4 });
				const auto parts = p.u8();
				if (parts & 1) {
					combatTargetCover();
				}
				if (parts & 4) {
					combatTargetCover();
				}
				if (parts & 0x10) {
					locationRef();
					p.skip({ 4, 4, 4 });
					p.ref();
				}
				if (parts & 0x20) {
					p.skip({ 1, 1, 4, 4 });
					p.ref();
					locationRef();
				}
				if (parts & 2) {
					combatSearch();
				}
				if (parts & 8) {
					combatSearch();
				}
				p.cnt([&] { p.skip({ 4, 4 }); });
				p.cnt([&] {
					locationRef();
					p.skip({ 4 });
				});
				p.skip({ 4, 1 });
				const auto a = p.u8();
				for (int i = 0; i < 5; ++i) {
					if (a & (1 << i)) {
						p.ref();
						p.ref();
					}
				}
				for (int i = 0; i < 2; ++i) {
					p.ref();
					timer();
				}
				p.u32();
				p.ref();
				p.skip({ 1, 4 });
				for (int i = 0; i < 11; ++i) {
					timer();
				}
			}
			void combatProcedure()
			{
				const auto k = p.u8();
				if (k == 0xFF) {
					return;
				}
				p.u32();
				switch (k) {
				case 0: p.skip({ 4, 12 }); for (int i = 0; i < 5; ++i) timer(); break;
				case 1: p.skip({ 4, 4, 4, 4 }); for (int i = 0; i < 6; ++i) timer(); p.skip({ 4, 1, 4 }); break;
				case 2: p.skip({ 4, 1, 12, 12, 1 }); timer(); break;
				case 3: p.skip({ 4, 4, 4 }); p.ref(); break;
				case 4: p.skip({ 4, 4 }); break;
				case 5:
				case 11: p.ref(); p.u8(); break;
				case 6:
					p.u32();
					locationRef();
					locationRef();
					p.u32();
					p.ref();
					p.skip({ 4, 4 });
					for (int i = 0; i < 4; ++i) timer();
					p.skip({ 12, 1, 1 });
					break;
				case 7: p.skip({ 4, 1, 12, 12, 12 }); for (int i = 0; i < 6; ++i) timer(); break;
				case 8: p.ref(); p.ref(); p.u8(); break;
				case 9: p.skip({ 4, 4 }); timer(); p.skip({ 12, 12, 1, 1, 1 }); break;
				case 10: p.u32(); locationRef(); for (int i = 0; i < 3; ++i) timer(); p.ref(); break;
				case 12:
					p.skip({ 4, 4, 4, 4 });
					timer();
					timer();
					p.skip({ 1, 1, 1, 12 });
					locationRef();
					locationRef();
					p.skip({ 1, 4 });
					break;
				default: throw Bad("combat procedure type " + std::to_string(k));
				}
			}
			void combatController()
			{
				tesPackage(18);
				p.ref();
				p.ref();
				p.u32();
				combatState();
				combatProcedure();
				combatProcedure();
				p.cnt([&] { combatProcedure(); });
				if (p.u8()) {
					const auto k = p.u32();
					if (k > p.left()) {
						throw Bad("combat plans do not fit");
					}
					for (std::uint32_t i = 0; i < k; ++i) {
						p.skip({ 1, 4 });
					}
					p.skip({ 4, 1 });
				}
				p.skip({ 1, 4 });
				timer();
				p.skip({ 1, 4, 4, 4, 1, 1, 1, 4, 4, 12, 1, 12, 1, 1, 1, 1 });
			}
			void packageBody(std::uint8_t t)
			{
				switch (t) {
				case 21: p.cnt([&] { p.skip({ 1, 2 }); }); break;
				case 18: combatController(); break;
				case 15:
				case 28:
					tesPackage(t);
					for (int i = 0; i < 6; ++i) {
						p.ref();
					}
					p.skip({ 4, 1, 1, 1, 1, 1, 1, 1, 4, 4, 1, 1, 1 });
					if (p.u8()) {
						p.cnt([&] { dialogue(); });
						p.u16();
						p.u16();
						p.u16();  // (checked on saves: three, see ChangeFormFNV.h)
					}
					break;
				case 22:
					tesPackage(t);
					p.skip({ 1, 1, 12, 4, 1, 1, 1 });
					p.ref();
					p.ref();
					p.refs();
					break;
				case 23:
					tesPackage(t);
					p.skipN(4, 5);
					p.ref();
					p.ref();
					break;
				case 24:
					tesPackage(t);
					p.skip({ 4, 4, 4, 4, 1, 12 });
					p.cnt([&] {
						p.skip({ 4, 4, 4, 12, 12, 1, 1 });
						p.ref();
						p.ref();
					});
					break;
				case 39:
					tesPackage(t);
					p.by(12);
					break;
				default: tesPackage(t); break;
				}
			}
			void actorPackage()
			{
				const auto pk = p.ref();
				if (!pk) {
					return;
				}
				if (pk & 0x800000) {
					const auto t = p.u8();
					if (t != 0xFF) {
						packageBody(t);
					}
				}
				const auto k = p.u8();
				if (k != 0xFF) {
					actorPackageData(k);
				}
				p.skip({ 4, 4, 4 });
				p.ref();
			}
			void effects(std::vector<Effect>* a_out = nullptr, Span* a_span = nullptr)
			{
				if (a_span) {
					a_span->begin = p.o;
				}
				p.cnt([&] {
					Effect e;
					e.span.begin = p.o;
					e.item = p.ref();
					e.index = p.u8();
					e.type = p.vs();
					e.dataSize = p.vs();
					p.take(e.dataSize);
					e.span.end = p.o;
					if (a_out) {
						a_out->push_back(e);
					}
				});
				if (a_span) {
					a_span->end = p.o;
				}
			}

			Extra extra(bool npc)
			{
				Extra e;
				e.span.begin = p.o;
				const auto k = e.type = p.u8();
				switch (k) {
				case 0x0D: e.ref = p.ref(); scriptLocals(); break;
				case 0x16:
				case 0x1F:
				case 0x3E:
				case 0x29:
				case 0x90:
				case 0x91: break;
				case 0x18: p.ref(); p.skip({ 12, 4 }); break;
				case 0x19: p.ref(); p.ref(); p.skip({ 4, 1, 1, 1 }); break;
				case 0x1A:
					if (p.ref()) {
						packageBody(23);
					}
					break;
				case 0x1B: p.cnt([&] { p.ref(); p.u8(); }); break;
				case 0x73: p.cnt([&] { p.ref(); p.skip({ 4, 4 }); }); break;
				case 0x1D: p.cnt([&] { e.refs.push_back(p.ref()); }); break;
				case 0x7C: p.refs(); break;
				case 0x1C: case 0x39: case 0x46: case 0x49: case 0x55: case 0x6C: case 0x89:
				case 0x21: case 0x22: case 0x3C: case 0x3F: case 0x74: e.ref = p.ref(); break;
				case 0x23: p.u32(); break;
				case 0x24: e.value = static_cast<std::int16_t>(p.u16()); break;
				case 0x25: e.fvalue = p.f32(); break;
				case 0x27: case 0x28: case 0x30: case 0x56: case 0x5D: p.u32(); break;
				case 0x26: p.u8(); break;
				case 0x1E: case 0x54: case 0x5C: case 0x60: p.u32(); break;
				case 0x2A: p.u8(); p.u8(); p.ref(); p.u32(); p.u32(); break;
				case 0x2B: p.by(12); p.by(12); p.u8(); p.ref(); break;
				case 0x2C: case 0x4A: case 0x8D: case 0x4E: p.u8(); break;
				case 0x2E: {
					e.ref = p.ref();
					e.ref2 = p.ref();
					const auto f = p.u32();
					actorBase(f, npc, false);
				} break;
				case 0x2F: p.skip({ 4, 1 }); break;
				case 0x32: p.ref(); p.ref(); p.ref(); break;
				case 0x33: p.ref(); effects(); break;
				case 0x35: p.cnt([&] { p.skip({ 4, 4 }); }); break;
				case 0x45: p.cnt([&] { p.u32(); }); break;
				case 0x4D:
					p.wstr();
					p.skipN(1, 5);
					for (int i = 0; i < 4; ++i) {
						p.ref();
					}
					break;
				case 0x50: p.u8(); p.u8(); break;
				case 0x5B: p.ref(); p.u32(); break;
				case 0x5E: p.cnt([&] { p.ref(); p.u8(); }); break;
				case 0x5F:
					p.skip({ 2, 4, 4, 1 });
					p.ref();
					p.cnt([&] {
						p.skip({ 1, 1, 1, 1 });
						p.refs();
					});
					break;
				case 0x6E: p.ref(); p.by(4); break;
				case 0x70: {
					const auto t = p.u8();
					if (t != 0xFF) {
						actorPackageData(t);
					}
				} break;
				case 0x75: p.ref(); p.ref(); p.u8(); break;
				case 0x8B:
					p.by(12);
					p.ref();
					p.u32();
					p.cnt([&] {
						p.by(12);
						p.ref();
						p.by(12);
						p.ref();
						p.u8();
					});
					break;
				case 0x8F: p.wstr(); p.wstr(); break;
				case 0x92: p.skip({ 4, 4 }); break;
				default: throw Bad("extra data type " + std::to_string(k) + " is not one the game saves");
				}
				e.span.end = p.o;
				return e;
			}
			std::vector<Extra> extraList(bool npc)
			{
				std::vector<Extra> out;
				p.cnt([&] { out.push_back(extra(npc)); });
				return out;
			}
			Item itemChange(bool npc)
			{
				Item it;
				it.span.begin = p.o;
				it.itemRef = p.ref();
				it.countAt = p.o;
				it.count = static_cast<std::int32_t>(p.u32());
				p.cnt([&] {
					auto l = extraList(npc);
					for (const auto& e : l) {
						it.worn = it.worn || e.type == 0x16;
					}
					it.stacks.push_back(std::move(l));
				});
				it.span.end = p.o;
				return it;
			}
			void referenceData(std::uint32_t f, bool actor, bool npc)
			{
				if (f & 1) {
					d.hasFormFlags = true;
					d.formFlags = p.u32();
				}
				if (f & 0x10) {
					p.f32();
				}
				if (f & (actor ? kActorExtra : kRefrExtra)) {
					d.extrasSpan.begin = p.o;
					d.extras = extraList(npc);
					d.extrasSpan.end = p.o;
				}
				if (f & 0x08000020) {
					d.hasInventory = true;
					d.inventorySpan.begin = d.inventoryCount.begin = p.o;
					const auto k = p.vs();
					d.inventoryCount.end = p.o;
					if (k > p.left()) {
						throw Bad("inventory count does not fit");
					}
					for (std::uint32_t i = 0; i < k; ++i) {
						d.items.push_back(itemChange(npc));
					}
					d.inventorySpan.end = p.o;
				}
				if ((f & 0x10000000) && !actor) {
					p.take(p.vs());
				}
			}
			void lowProcess(std::uint32_t f)
			{
				p.skip({ 4, 4, 4 });
				actorPackage();
				p.skip({ 1, 4 });
				p.ref();
				p.skip({ 4, 4, 4, 1, 2, 4, 4 });
				for (int i = 0; i < 5; ++i) {
					p.ref();
				}
				p.refs();
				if (f & 0x200000) {
					p.cnt([&] {
						p.u8();
						p.f32();
					});
				}
			}
			void middleLow(std::uint32_t f)
			{
				lowProcess(f);
				p.u32();
				if (f & 0x100000) {
					p.cnt([&] {
						p.u8();
						p.f32();
					});
				}
			}
			void middleHigh(std::uint32_t f)
			{
				middleLow(f);
				p.skip({ 1, 1, 1, 4, 4, 4, 1, 12, 4, 1, 1, 1, 2, 12, 1, 1, 1, 1, 4, 1, 4, 4, 1, 1, 1, 2, 4, 1, 4, 4, 1, 1, 4, 4, 4, 4, 1 });
				for (int i = 0; i < 4; ++i) {
					p.ref();
				}
				p.u32();
				p.refs();
				actorPackage();
				if (f & 0x10000000) {
					p.take(p.vs());
				}
				effects();
				for (int i = 0; i < 3; ++i) {
					p.ref();
				}
				p.cnt([&] {
					p.ref();
					p.skip({ 4, 4, 1, 1, 1, 1, 1, 1 });
				});
			}
			void queued()
			{
				p.ref();
				p.skip({ 1, 4, 12, 4, 1, 1, 1, 4, 1 });
			}
			void high(std::uint32_t f)
			{
				middleHigh(f);
				p.skip({ 1, 1, 1, 1, 2, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 2, 2, 2, 1, 12, 4, 4, 4, 4, 4, 4, 1, 4, 1, 4, 1, 4, 4, 1, 4, 4, 4, 1, 1,
					4, 4, 1, 1, 4, 4, 1, 4, 4, 4, 4, 4, 1, 1, 4, 1, 4, 1, 1, 4, 1, 1, 1, 1 });
				for (int i = 0; i < 7; ++i) {
					p.ref();
				}
				for (int i = 0; i < 6; ++i) {
					p.ref();
					p.u8();
				}
				for (int i = 0; i < 3; ++i) {
					p.refs();
				}
				if (p.u8()) {
					dialogue();
				}
				p.cnt([&] {
					const auto k = p.u8();
					p.skip({ 4, 4, 12 });
					if (k == 1) {
						p.by(12);
					}
					p.skip({ 4, 4 });
					p.ref();
					p.ref();
				});
				p.cnt([&] { queued(); });
				p.cnt([&] { queued(); });
				if (p.u8()) {
					p.skip({ 4, 12, 4, 4 });
					p.ref();
				}
				p.take(p.vs());
			}
			void mobile(std::uint32_t f, bool actor, bool npc)
			{
				const auto lvl = p.u8();
				d.processLevel = lvl;
				referenceData(f, actor, npc);
				p.skip({ 1, 1, 1, 1, 1, 1, 1, 1, 4, 4, 1, 1 });
				p.ref();
				p.ref();
				switch (lvl) {
				case 0xFF: break;
				case 0: high(f); break;
				case 1: middleHigh(f); break;
				case 2: middleLow(f); break;
				case 3: lowProcess(f); break;
				default: throw Bad("process level " + std::to_string(lvl));
				}
			}
			void mover(bool player)
			{
				p.skip({ 2, 2, 1, 4, 1, 4, 1, 1, 12, 12, 4, 1, 1, 1, 1, 1, 4, 4, 4 });
				pathingLocation();
				p.ref();
				const auto parts = p.u8();
				if (parts & 1) {
					pathingRequest(p.u8());
				}
				if (parts & 2) {
					pathingSolution();
				}
				if (parts & 8) {
					detailedPathHandler();
				} else if (parts & 4) {
					p.skip({ 4, 4, 4 });
				}
				if (player) {
					p.skip({ 12, 4, 4, 4 });
				}
			}
			void actor(std::uint32_t f, bool achr, bool player)
			{
				mobile(f, true, achr);
				// Actor::SaveGame's fixed run (sizes); [3] bProcessMe, [19] bPlayerTeammate
				static constexpr int kFixed[31] = { 4, 1, 1, 1, 1, 4, 1, 4, 1, 1, 1, 1, 1, 1, 4, 4, 4, 1, 1, 1, 4, 4, 1, 1, 4, 1, 4, 1, 4, 4, 4 };
				for (int i = 0; i < 31; ++i) {
					const auto* v = p.by(static_cast<std::size_t>(kFixed[i]));
					if (i == 3) {
						d.processMe = *v != 0;
					} else if (i == 19) {
						d.teammate = *v != 0;
					}
				}
				for (int i = 0; i < 3; ++i) {
					p.ref();
				}
				if (f & 0x400) {
					d.hasLifeState = true;
					d.lifeState = p.u8();
				}
				if (f & 0x80000) {
					p.cnt([&] {
						p.ref();
						p.u32();
					});
				}
				if (f & 0x800000) {
					p.cnt([&] {
						p.u8();
						p.f32();
					});
				}
				if (f & 0x400000) {
					p.cnt([&] {
						p.u8();
						p.f32();
					});
				}
				mover(player);
				if (achr) {
					p.skip({ 1, 1 });
				}
			}
			void player(std::uint32_t f)
			{
				d.player = true;
				d.playerAVAt = p.o;
				p.skipN(4, 231);
				p.f32();
				actor(f, true, true);
				if (f & 0x10000000) {
					p.take(p.vs());
				}
				p.skip({ 1, 1, 1, 1, 4, 4, 4, 4, 1, 1, 4, 4, 1, 4, 1, 1, 1, 1, 4, 12, 4, 4, 4, 1, 4, 4, 4, 1, 4, 4, 1, 1, 4, 4, 4, 4, 1, 1, 1,
					4, 4, 4, 4, 4, 4, 4, 4, 1, 1, 1, 1, 1, 1, 4, 4 });
				p.skipN(4, 5);
				p.skip({ 1, 4 });
				d.activeQuest = p.ref();
				for (int i = 0; i < 10; ++i) {
					p.ref();
				}
				p.refs();  // topics
				p.refs();  // notes
				p.cnt([&] { itemChange(true); });  // Rock-It Launcher ammo
				p.cnt([&] {
					p.ref();
					p.skip({ 1, 1 });
				});
				d.perksSpan.begin = p.o;
				p.cnt([&] {
					const auto r = p.ref();
					d.perks.emplace_back(r, p.u8());
				});
				d.perksSpan.end = p.o;
				p.cnt([&] {
					p.skip({ 4, 4 });
					p.ref();
				});
				p.cnt([&] { p.skip({ 4, 4, 2 }); });
				p.refs();
				p.refs();
				p.skipN(4, 5);
				p.cnt([&] {
					p.ref();
					p.skip({ 1, 1 });
				});
				p.cnt([&] {
					p.ref();
					p.u32();
				});
				effects(&d.playerEffects, &d.playerEffectsSpan);
				p.skip({ 4, 4, 4 });
				p.cnt([&] {
					p.ref();
					p.u8();
				});
				p.skip({ 1, 1 });
				p.u8();
				p.skipN(4, 8);
				for (int i = 0; i < 4; ++i) {
					p.refs();
				}
			}

			void initial(std::uint8_t t, std::uint32_t rid, std::uint32_t f)
			{
				d.initialSpan.begin = p.o;
				auto place = [&](const std::uint8_t* b) {
					d.space = std::uint32_t(b[0]) << 16 | std::uint32_t(b[1]) << 8 | b[2];
					std::memcpy(d.pos, b + 3, 12);
					std::memcpy(d.rot, b + 15, 12);
				};
				if (t <= kPFLA) {
					if (rid & 0x800000) {
						const auto* b = p.by(31);
						place(b);
						d.initialKind = 5;
						d.createdBase = std::uint32_t(b[28]) << 16 | std::uint32_t(b[29]) << 8 | b[30];
					} else if (f & 8) {
						const auto* b = p.by(34);
						place(b);
						d.initialKind = 6;
						d.editorCell = std::uint32_t(b[27]) << 16 | std::uint32_t(b[28]) << 8 | b[29];
					} else if (f & 6) {
						place(p.by(27));
						d.initialKind = 4;
					}
				} else if (t == kCELL && (f & 0x40000000)) {
					if (f & 0x30000000) {
						p.by((f & 0x20000000) ? 8 : 10);
						d.initialKind = (f & 0x20000000) ? 1 : 2;
					} else {
						p.by(4);
						d.initialKind = 3;
					}
				}
				d.initialSpan.end = p.o;
			}

			void body(std::uint8_t t, std::uint32_t rid, std::uint32_t f, std::uint32_t fid)
			{
				initial(t, rid, f);
				if (t <= kPFLA && (f & 4)) {
					d.hasHavok = true;
					d.havokSpan.begin = p.o;
					p.take(p.vs());
					d.havokSpan.end = p.o;
				}
				auto formFlags = [&] {
					if (f & 1) {
						d.hasFormFlags = true;
						d.formFlags = p.u32();
					}
				};
				switch (t) {
				case kREFR: referenceData(f, false, true); break;
				case kACHR:
				case kACRE:
					if (fid == 0x14) {
						player(f);
					} else {
						actor(f, t == kACHR, false);
					}
					break;
				case kPMIS:
				case kPGRE:
				case kPBEA:
				case kPFLA:
					mobile(f, false, true);
					p.skipN(4, 9);
					for (int i = 0; i < 3; ++i) {
						p.ref();
					}
					p.skip({ 12, 4, 1, 4, 16, 12, 4, 4, 4, 4, 4 });
					if (p.u8()) {
						itemChange(true);
					}
					p.cnt([&] {
						p.skip({ 12, 12, 4, 4, 1, 2, 2 });
						p.ref();
					});
					p.u8();
					if (t == kPMIS) {
						p.skip({ 4 });
					} else if (t == kPFLA) {
						p.skip({ 4, 4 });
					}
					break;
				case kQUST:
					formFlags();
					if (f & 2) {
						d.hasQuestFlags = true;
						d.questFlags = p.u8();
					}
					if (f & 4) {
						p.f32();
					}
					if (f & 0x80000000) {
						p.cnt([&] {
							const auto idx = p.u8();
							const bool done = p.u8() != 0;
							d.stages.emplace_back(idx, done);
							p.cnt([&] {
								p.u8();
								if (p.u8()) {
									p.by(4);
								}
							});
						});
					}
					if (f & 0x40000000) {
						scriptLocals();
					}
					if (f & 0x20000000) {
						p.cnt([&] {
							const auto i = p.u32();
							d.objectives.emplace_back(i, p.u32());
						});
					}
					break;
				case kCELL: {
					// seen data: an exterior's 32 bytes or an interior's list; the one that fills the data exactly
					const auto save = p.o;
					auto attempt = [&](bool a_interior) {
						p.o = save;
						formFlags();
						if (f & 2) {
							p.u8();
						}
						if (f & 0x80000000) {
							if (a_interior) {
								p.cnt([&] {
									p.u8();
									p.u8();
									p.by(32);
								});
							} else {
								p.by(32);
							}
						}
						if (f & 4) {
							p.wstr();
						}
						if (f & 8) {
							p.ref();
						}
						if (p.left()) {
							throw Bad("cell: bytes left over");
						}
					};
					if (!(f & 0x80000000)) {
						attempt(false);
						break;
					}
					int fits = 0;
					bool interior = false;
					for (bool i : { false, true }) {
						try {
							attempt(i);
							++fits;
							interior = i;
						} catch (const Bad&) {
						}
					}
					if (fits != 1) {
						throw Bad(fits ? "cell seen data fits both layouts" : "cell seen data fits neither layout");
					}
					attempt(interior);
				} break;
				case kNPC_:
				case kCREA: actorBase(f, t == kNPC_, true); break;
				case kFACT:
					formFlags();
					if (f & 4) {
						p.cnt([&] {
							p.ref();
							p.u32();
							p.u32();
						});
					}
					if (f & 2) {
						p.u32();
					}
					if (f & 0x80000000) {
						p.u32();
						p.u32();
					}
					break;
				case kCLAS:
					formFlags();
					if (f & 2) {
						p.skipN(4, 4);
					}
					break;
				case kCHAL:
				case kREPU:
					formFlags();
					p.u32();
					p.u32();
					break;
				case 24:
				case 44: throw Bad("MSTT / PCBE change forms are not decoded");
				default:
					formFlags();
					switch (t) {
					case 15: case 17: case 21: case 22: case 26: case 27: case 28: case 42: case 47: case 53: case 16:
						if (f & 2) {
							p.u32();
						}
						if (t == 16 && (f & 0x20)) {
							p.u8();
						}
						break;
					case 12: case 13: case 14: case 25:
						if (f & 4) {
							d.name = p.wstr();
						}
						if (t == 13 && (f & 0x800000)) {
							p.ref();
						}
						break;
					case 32:
						if (f & 2) {
							p.u8();
						}
						if (f & 0x80000000) {
							p.by(16);
						}
						break;
					case kFLST:
						if (f & 0x80000000) {
							const auto k = p.u32();
							if (k > p.left()) {
								throw Bad("form list does not fit");
							}
							for (std::uint32_t i = 0; i < k; ++i) {
								d.added.push_back(p.ref());
							}
						}
						break;
					case kLVLC:
					case kLVLN:
					case kLVLI:
						if (f & 0x80000000) {
							p.cnt([&] {
								d.added.push_back(p.ref());
								p.skip({ 2, 2, 4 });
							});
						}
						break;
					case 41:
						if (f & 0x80000000) {
							p.ref();
						}
						break;
					case 18: case 19: case 20: case 23: case 29: case 30: case 31: case 35: case 36: case 45: case 46: case 48: case 49:
					case 51: case 52: case 54: case kINFO: break;
					default: throw Bad("change form type " + std::to_string(t) + " is not decoded");
					}
					break;
				}
				if (p.left()) {
					throw Bad(std::to_string(p.left()) + " byte(s) left over");
				}
			}
		};
	}

	Data Decode(const SaveFile& a_save, const ChangeForm& a_cf)
	{
		Data d;
		Pipe p{ a_cf.data.data(), a_cf.data.size() };
		Dec  dec{ p, a_cf.version, d };
		try {
			dec.body(a_cf.typeCode(), a_cf.refID.data, a_cf.changeFlags, a_save.formIDOf(a_cf.refID));
			d.ok = true;
		} catch (const std::exception& e) {
			d.ok = false;
			d.error = e.what();
		}
		return d;
	}

	std::vector<std::uint8_t> VsvalBytes(std::uint32_t a_value)
	{
		std::vector<std::uint8_t> out;
		if (a_value < 0x40) {
			out.push_back(static_cast<std::uint8_t>(a_value << 2));
		} else if (a_value < 0x4000) {
			const std::uint16_t v = static_cast<std::uint16_t>((a_value << 2) | 1);
			out.push_back(static_cast<std::uint8_t>(v));
			out.push_back(static_cast<std::uint8_t>(v >> 8));
		} else {
			const std::uint32_t v = (a_value << 2) | 2;
			for (int i = 0; i < 4; ++i) {
				out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
			}
		}
		out.push_back('|');
		return out;
	}
}
