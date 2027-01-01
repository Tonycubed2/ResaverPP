// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
#include "AiPicture.h"

#include "core/SnapshotDigest.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <fstream>
#include <iterator>

#ifdef _WIN32
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <windows.h>
#	include <objbase.h>
#	include <shlobj.h>
#	include <wincodec.h>
#endif

namespace ai
{
	namespace
	{
		std::string Base64(const std::vector<std::uint8_t>& a_data)
		{
			static const char* k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
			std::string        o;
			o.reserve((a_data.size() + 2) / 3 * 4);
			for (std::size_t i = 0; i < a_data.size(); i += 3) {
				const std::uint32_t v = (a_data[i] << 16) | (i + 1 < a_data.size() ? a_data[i + 1] << 8 : 0) | (i + 2 < a_data.size() ? a_data[i + 2] : 0);
				o += k[v >> 18];
				o += k[(v >> 12) & 63];
				o += i + 1 < a_data.size() ? k[(v >> 6) & 63] : '=';
				o += i + 2 < a_data.size() ? k[v & 63] : '=';
			}
			return o;
		}

		std::string Ext(const std::filesystem::path& a_p)
		{
			auto e = a_p.extension().string();
			for (auto& c : e) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return e;
		}

		void Add(std::vector<PictureFile>& a_out, const std::filesystem::path& a_dir)
		{
			std::error_code ec;
			for (std::filesystem::directory_iterator it(a_dir, std::filesystem::directory_options::skip_permission_denied, ec), end; !ec && it != end;
				 it.increment(ec)) {
				std::error_code e2;
				if (!it->is_regular_file(e2)) {
					continue;
				}
				const auto e = Ext(it->path());
				if (e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".bmp") {
					a_out.push_back({ it->path(), it->last_write_time(e2) });
				}
			}
		}

		std::string U8(const std::filesystem::path& a_p)
		{
			const auto u = a_p.u8string();
			return std::string(reinterpret_cast<const char*>(u.c_str()), u.size());
		}
		std::filesystem::path FromU8(const std::string& a_s) { return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(a_s.c_str()), a_s.size())); }

		std::string Ago(std::filesystem::file_time_type a_t)
		{
			const auto m = std::chrono::duration_cast<std::chrono::minutes>(std::filesystem::file_time_type::clock::now() - a_t).count();
			return m < 1 ? "just now" : m < 120 ? std::to_string(m) + " minutes ago" : m < 48 * 60 ? std::to_string(m / 60) + " hours ago" : std::to_string(m / 1440) + " days ago";
		}

#ifdef _WIN32
		template <class T>
		struct Com
		{
			T* p = nullptr;
			~Com()
			{
				if (p) {
					p->Release();
				}
			}
			T*  operator->() const { return p; }
			T** put() { return &p; }
		};

		std::filesystem::path Known(const KNOWNFOLDERID& a_id)
		{
			PWSTR                 raw = nullptr;
			std::filesystem::path out;
			if (SUCCEEDED(SHGetKnownFolderPath(a_id, 0, nullptr, &raw)) && raw) {
				out = raw;
			}
			CoTaskMemFree(raw);
			return out;
		}
#endif
	}

	std::vector<PictureFile> FindPictures(const std::vector<std::filesystem::path>& a_skse, const std::filesystem::path& a_game)
	{
		std::vector<PictureFile> out;
#ifdef _WIN32
		if (const auto p = Known(FOLDERID_Pictures); !p.empty()) {
			Add(out, p);
			Add(out, p / "Screenshots");
		}
#endif
		for (const auto& dir : a_skse) {
			// only the newest snapshots' pictures: each has about 20 of the same view
			std::vector<PictureFile> shots;
			std::error_code          ec;
			for (std::filesystem::directory_iterator it(dir / "Snapshot", std::filesystem::directory_options::skip_permission_denied, ec), end; !ec && it != end;
				 it.increment(ec)) {
				std::error_code e2;
				const auto      p = it->path() / "00 normal.png";
				if (it->is_directory(e2) && std::filesystem::is_regular_file(p, e2)) {
					shots.push_back({ p, std::filesystem::last_write_time(p, e2) });
				}
			}
			out.insert(out.end(), shots.begin(), shots.end());
		}
		if (!a_game.empty()) {
			Add(out, a_game);
		}
		std::sort(out.begin(), out.end(), [](const PictureFile& a, const PictureFile& b) { return a.time > b.time; });
		return out;
	}

	bool EncodePicture(const std::filesystem::path& a_path, unsigned a_maxSide, std::string& a_base64, std::string& a_mime, unsigned& a_width, unsigned& a_height,
		std::string& a_error)
	{
		std::error_code ec;
		if (!std::filesystem::is_regular_file(a_path, ec)) {
			a_error = "no such picture file";
			return false;
		}
#ifdef _WIN32
		const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
		struct Uninit
		{
			bool on;
			~Uninit()
			{
				if (on) {
					CoUninitialize();
				}
			}
		} un{ SUCCEEDED(init) };
		auto fail = [&](const char* a_what, HRESULT a_hr) {
			char b[96];
			std::snprintf(b, sizeof(b), "could not %s (error %08lX)", a_what, static_cast<unsigned long>(a_hr));
			a_error = b;
			return false;
		};
		Com<IWICImagingFactory> wic;
		HRESULT                 hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, reinterpret_cast<void**>(wic.put()));
		if (FAILED(hr)) {
			return fail("start Windows' picture reader", hr);
		}
		Com<IWICBitmapDecoder>     dec;
		Com<IWICBitmapFrameDecode> frame;
		if (FAILED(hr = wic->CreateDecoderFromFilename(a_path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, dec.put())) ||
			FAILED(hr = dec->GetFrame(0, frame.put()))) {
			return fail("read the picture", hr);
		}
		UINT w = 0, h = 0;
		frame->GetSize(&w, &h);
		if (!w || !h) {
			a_error = "the picture is empty";
			return false;
		}
		const double k = std::min(1.0, static_cast<double>(a_maxSide) / std::max(w, h));
		a_width = std::max(1u, static_cast<unsigned>(w * k + 0.5));
		a_height = std::max(1u, static_cast<unsigned>(h * k + 0.5));
		// 24 bit first: a JPEG has no transparency, and some captures carry an empty alpha channel
		Com<IWICFormatConverter> conv;
		if (FAILED(hr = wic->CreateFormatConverter(conv.put())) ||
			FAILED(hr = conv->Initialize(frame.p, GUID_WICPixelFormat24bppBGR, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
			return fail("convert the picture", hr);
		}
		Com<IWICBitmapScaler> scaled;
		if (FAILED(hr = wic->CreateBitmapScaler(scaled.put())) || FAILED(hr = scaled->Initialize(conv.p, a_width, a_height, WICBitmapInterpolationModeFant))) {
			return fail("make the picture smaller", hr);
		}
		Com<IStream>               mem;
		Com<IWICBitmapEncoder>     enc;
		Com<IWICBitmapFrameEncode> out;
		Com<IPropertyBag2>         bag;
		if (FAILED(hr = CreateStreamOnHGlobal(nullptr, TRUE, mem.put())) || FAILED(hr = wic->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, enc.put())) ||
			FAILED(hr = enc->Initialize(mem.p, WICBitmapEncoderNoCache)) || FAILED(hr = enc->CreateNewFrame(out.put(), bag.put()))) {
			return fail("write the picture", hr);
		}
		{
			PROPBAG2 opt{};
			wchar_t  name[] = L"ImageQuality";
			opt.pstrName = name;
			VARIANT v{};
			v.vt = VT_R4;
			v.fltVal = 0.85f;
			if (bag.p) {
				bag->Write(1, &opt, &v);
			}
		}
		WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;
		if (FAILED(hr = out->Initialize(bag.p)) || FAILED(hr = out->SetSize(a_width, a_height)) || FAILED(hr = out->SetPixelFormat(&fmt)) ||
			FAILED(hr = out->WriteSource(scaled.p, nullptr)) || FAILED(hr = out->Commit()) || FAILED(hr = enc->Commit())) {
			return fail("write the picture", hr);
		}
		STATSTG st{};
		if (FAILED(hr = mem->Stat(&st, STATFLAG_NONAME)) || !st.cbSize.QuadPart) {
			return fail("write the picture", hr);
		}
		std::vector<std::uint8_t> data(static_cast<std::size_t>(st.cbSize.QuadPart));
		LARGE_INTEGER             zero{};
		ULONG                     got = 0;
		mem->Seek(zero, STREAM_SEEK_SET, nullptr);
		mem->Read(data.data(), static_cast<ULONG>(data.size()), &got);
		data.resize(got);
		a_base64 = Base64(data);
		a_mime = "image/jpeg";
		return true;
#else
		// (the Linux build is for tests: the file is sent as it is)
		(void)a_maxSide;
		const auto e = Ext(a_path);
		std::ifstream             f(a_path, std::ios::binary);
		std::vector<std::uint8_t> data{ std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>() };
		if (data.empty() || data.size() > 5 * 1024 * 1024 || e == ".bmp") {
			a_error = "this picture cannot be sent from here";
			return false;
		}
		a_width = a_height = 0;
		a_base64 = Base64(data);
		a_mime = e == ".png" ? "image/png" : "image/jpeg";
		return true;
#endif
	}

	std::vector<Tool> LookTools()
	{
		return {
			{ "look_around",
				"Skyrim: everything that goes on around the player right now: where the player is, who is near by (what scene, package and quest each "
				"is in), the trigger boxes and objects that belong to quests, and every quest with something here, the likeliest first, with its "
				"stages, objectives and scenes (playing or not, the phase, each actor and what is wrong with them). Use it FIRST whenever the user "
				"means something near them without naming it (\"this quest\", \"restart the scene\", \"why is he just standing there\"). Read from the "
				"running game; when that is not connected, from the newest Snapshot report.",
				R"J({"type":"object","properties":{"radius":{"type":"integer","description":"how far to look outdoors, in game units (default 4000; a house is about 1000 wide; 200-30000)"},"quests":{"type":"integer","description":"how many quests in full (default 10)"}}})J" },
			{ "view_picture",
				"Look at a picture of the game: the newest screenshot the user took (Super Screen Capture's in the Pictures folder, Windows' own, the "
				"game folder's, the Snapshot mod's), or the one given. You see the picture itself. Use it when the user says they took a picture, "
				"screenshot or snapshot. Compare what you see (who is there, names, subtitles, the place, messages) with look_around.",
				R"J({"type":"object","properties":{"path":{"type":"string","description":"a picture file (default: the newest)"},"number":{"type":"integer","description":"1 = the newest (default), 2 = the one before..."},"list":{"type":"boolean","description":"only list the newest pictures"}}})J" },
			{ "read_snapshot",
				"Read a report of the Snapshot mod (the user holds L in the game to take one): where the player was, who was near by, the running quests with "
				"something there, their stages, objectives and playing scenes. The newest one unless a path is given. It is how things were at that "
				"moment; look_around shows them now.",
				R"J({"type":"object","properties":{"path":{"type":"string","description":"a Snapshot report.txt (default: the newest)"},"number":{"type":"integer","description":"1 = the newest (default), 2 = the one before..."},"quests":{"type":"integer","description":"how many quests in full (default 12)"},"list":{"type":"boolean","description":"only list the reports"}}})J" },
		};
	}

	namespace
	{
		long long Number(const ess::json::Value& a_args, const char* a_key, long long a_default)
		{
			const auto* v = a_args.get(a_key);
			return v && v->type == ess::json::Value::Type::kNumber ? static_cast<long long>(v->n)
			       : v && v->type == ess::json::Value::Type::kString && !v->s.empty() ? std::atoll(v->s.c_str()) : a_default;
		}
		bool Flag(const ess::json::Value& a_args, const char* a_key)
		{
			const auto* v = a_args.get(a_key);
			return v && ((v->type == ess::json::Value::Type::kBool && v->b) || (v->type == ess::json::Value::Type::kString && v->s == "true"));
		}
	}

	std::string ViewPicture(Chat& a_chat, const ess::json::Value& a_args, const std::vector<std::filesystem::path>& a_skse, const std::filesystem::path& a_game,
		std::string& a_shown, bool& a_error)
	{
		auto path = FromU8(a_args.str("path"));
		if (path.empty() || Flag(a_args, "list")) {
			const auto all = FindPictures(a_skse, a_game);
			if (all.empty()) {
				a_error = true;
				a_shown = "looked for pictures";
				return "no pictures found in the Pictures folder, its Screenshots folder, the game folder or the Snapshot folder. Ask the user to take one (or give its path).";
			}
			if (Flag(a_args, "list")) {
				a_shown = "listed the pictures";
				std::string o;
				for (std::size_t i = 0; i < all.size() && i < 25; ++i) {
					o += std::to_string(i + 1) + ". " + U8(all[i].path) + "  " + Ago(all[i].time) + "\n";
				}
				return o;
			}
			const auto n = static_cast<std::size_t>(std::max(1LL, Number(a_args, "number", 1)));
			if (n > all.size()) {
				a_error = true;
				return "there are only " + std::to_string(all.size()) + " pictures";
			}
			path = all[n - 1].path;
		}
		a_shown = "looked at the picture " + U8(path.filename());
		Picture     p;
		unsigned    w = 0, h = 0;
		std::string why;
		// 1568: the largest side the common engines use in full
		if (!EncodePicture(path, 1568, p.data, p.mime, w, h, why)) {
			a_error = true;
			return why + ": " + U8(path);
		}
		std::error_code ec;
		const auto      t = std::filesystem::last_write_time(path, ec);
		a_chat.attach(std::move(p));
		return "the picture " + U8(path) + (ec ? std::string() : ", taken " + Ago(t)) + " (if that is long ago, it may not be the one the user means: list shows the others)";
	}

	std::string ReadSnapshot(const ess::json::Value& a_args, const std::vector<std::filesystem::path>& a_skse, std::string& a_shown, bool& a_error)
	{
		a_shown = "read a Snapshot report";
		auto path = FromU8(a_args.str("path"));
		std::string when;
		std::error_code ec;
		if (!path.empty() && std::filesystem::is_directory(path, ec)) {
			path /= "Snapshot report.txt";
		}
		if (path.empty() || Flag(a_args, "list")) {
			const auto all = ess::snapshot::FindReports(a_skse);
			if (all.empty()) {
				a_error = true;
				return "no Snapshot report found (the Snapshot mod writes one when the player holds L in the game; it is an own mod on Nexus)";
			}
			if (Flag(a_args, "list")) {
				std::string o;
				for (std::size_t i = 0; i < all.size() && i < 25; ++i) {
					o += std::to_string(i + 1) + ". " + U8(all[i].path) + "  " + Ago(all[i].time) + "\n";
				}
				return o;
			}
			const auto n = static_cast<std::size_t>(std::max(1LL, Number(a_args, "number", 1)));
			if (n > all.size()) {
				a_error = true;
				return "there are only " + std::to_string(all.size()) + " reports";
			}
			path = all[n - 1].path;
			when = " (" + Ago(all[n - 1].time) + ")";
		}
		std::string why;
		auto        text = ess::snapshot::Digest(path, static_cast<std::size_t>(std::clamp(Number(a_args, "quests", 12), 1LL, 60LL)), why);
		if (text.empty()) {
			a_error = true;
			return why + ": " + U8(path);
		}
		return "report " + U8(path) + when + "\n\n" + text;
	}
}
