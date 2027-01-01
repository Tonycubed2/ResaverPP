// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
#include "Ai.h"

#include "Net.h"
#include "core/Json.h"
#include "core/Lang.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>

namespace ai
{
	using ess::json::Quote;
	using ess::json::Value;

	const std::vector<Preset>& Presets()
	{
		static const std::vector<Preset> v = {
			{ N_("Anthropic (Claude)"), Api::kAnthropic, "https://api.anthropic.com", "claude-sonnet-5-5", true,
				N_("Key from console.anthropic.com. Paid per use.") },
			{ N_("OpenAI (ChatGPT)"), Api::kOpenAI, "https://api.openai.com/v1", "", true,
				N_("Key from platform.openai.com. Paid per use. Use List models to pick one.") },
			{ N_("Google Gemini"), Api::kOpenAI, "https://generativelanguage.googleapis.com/v1beta/openai", "", true,
				N_("Key from aistudio.google.com (has a free tier). Use List models to pick one.") },
			{ N_("OpenRouter"), Api::kOpenAI, "https://openrouter.ai/api/v1", "", true,
				N_("One key for many engines (openrouter.ai). Pick a model that supports tools.") },
			{ N_("Ollama (on this PC)"), Api::kOpenAI, "http://localhost:11434/v1", "", false,
				N_("Free, runs on your PC, nothing leaves it. Needs a model with tool support (e.g. qwen3, llama3.1); small models make "
				"more mistakes.") },
			{ N_("LM Studio (on this PC)"), Api::kOpenAI, "http://localhost:1234/v1", "", false,
				N_("Free, runs on your PC. Start its local server first; pick a model with tool support.") },
			{ N_("Other (OpenAI-compatible)"), Api::kOpenAI, "", "", true,
				N_("Any server that speaks the OpenAI chat completions API (KoboldCpp, a CHIM / Mantella setup's engine...).") },
		};
		return v;
	}

	namespace
	{
		std::mutex  g_logM;
		std::filesystem::path g_logFile;
	}

	void SetLogFile(const std::filesystem::path& a_path)
	{
		std::lock_guard l(g_logM);
		g_logFile = a_path;
	}

	void Log(const std::string& a_line)
	{
		std::lock_guard l(g_logM);
		if (g_logFile.empty()) {
			return;
		}
		std::ofstream f(g_logFile, std::ios::app | std::ios::binary);
		const auto t = std::time(nullptr);
		char       stamp[32];
		std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", std::localtime(&t));
		f << stamp << "  " << a_line << "\n";
	}

	void FixApi(Settings& a_s)
	{
		const auto& v = Presets();
		a_s.preset = std::clamp(a_s.preset, 0, static_cast<int>(v.size()) - 1);
		const auto& p = v[static_cast<std::size_t>(a_s.preset)];
		if (std::string(p.name).rfind("Other", 0) != 0) {
			a_s.api = p.api;
		}
	}

	namespace
	{
		std::string Trimmed(std::string s)
		{
			while (!s.empty() && (s.back() == '/' || s.back() == ' ')) {
				s.pop_back();
			}
			return s;
		}

		std::string Endpoint(const Settings& a_s, const char* a_what)  // a_what: "chat" or "models"
		{
			auto base = Trimmed(a_s.baseUrl);
			if (a_s.api == Api::kAnthropic) {
				if (base.size() < 3 || base.substr(base.size() - 3) != "/v1") {
					base += "/v1";
				}
				return base + (std::string(a_what) == "chat" ? "/messages" : "/models");
			}
			return base + (std::string(a_what) == "chat" ? "/chat/completions" : "/models");
		}

		// a request with its answer in the log (header names only, never the key)
		net::Response Send(const std::string& a_method, const std::string& a_url, const net::Headers& a_h, const std::string& a_body,
			const std::atomic<bool>& a_cancel, int a_timeout)
		{
			std::string names;
			for (const auto& [k, v] : a_h) {
				names += (names.empty() ? "" : ", ") + k + (k == "x-api-key" || k == "Authorization" ? "(" + std::to_string(v.size()) + " chars)" : ": " + v);
			}
			Log(a_method + " " + a_url + "  headers: " + names + "  body: " + std::to_string(a_body.size()) + " bytes");
			const auto t0 = std::chrono::steady_clock::now();
			auto r = net::Request(a_method, a_url, a_h, a_body, a_cancel, a_timeout);
			const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
			Log("  -> HTTP " + std::to_string(r.status) + " in " + std::to_string(ms) + " ms" + (r.error.empty() ? "" : "  error: " + r.error) +
			    "  answer (" + std::to_string(r.body.size()) + " bytes): " + r.body.substr(0, r.status == 200 ? 600 : 3000));
			return r;
		}

		net::Headers HeadersFor(const Settings& a_s)
		{
			// the key as pasted can carry spaces, line breaks or invisible characters from a web page: printable ASCII only
			std::string key;
			for (char c : a_s.apiKey) {
				if (c > ' ' && c < 127) {
					key += c;
				}
			}
			net::Headers h = { { "Content-Type", "application/json" } };
			if (a_s.api == Api::kAnthropic) {
				h.push_back({ "anthropic-version", "2023-06-01" });
				h.push_back({ "x-api-key", key });
			} else if (!key.empty()) {
				h.push_back({ "Authorization", "Bearer " + key });
			}
			if (a_s.baseUrl.find("openrouter.ai") != std::string::npos) {
				h.push_back({ "HTTP-Referer", "https://www.nexusmods.com/skyrimspecialedition/mods/196293" });
				h.push_back({ "X-Title", "ReSaver Plus" });
			}
			return h;
		}

		std::string ErrorText(const net::Response& r)
		{
			if (r.status == 0) {
				return r.error.empty() ? tr("no answer from the AI engine") : r.error;
			}
			std::string msg;
			try {
				const auto v = ess::json::Parse(r.body);
				if (const auto* e = v.get("error")) {
					msg = e->type == Value::Type::kString ? e->s : e->str("message");
				}
				if (msg.empty()) {
					msg = v.str("message");
				}
			} catch (...) {
			}
			if (msg.empty()) {
				msg = r.body.substr(0, 400);
			}
			std::string hint;
			if (r.status == 401 || r.status == 403) {
				hint = tr(" (the API key is wrong or missing)");
			} else if (r.status == 404) {
				hint = tr(" (wrong address or model name)");
			} else if (r.status == 429) {
				hint = tr(" (too many requests or no credit left)");
			}
			return tr("the AI engine answered HTTP ") + std::to_string(r.status) + hint + ": " + msg;
		}

		std::string ToolsJson(const std::vector<Tool>& a_tools, Api a_api)
		{
			std::string o = "[";
			for (std::size_t i = 0; i < a_tools.size(); ++i) {
				const auto& t = a_tools[i];
				o += i ? "," : "";
				if (a_api == Api::kAnthropic) {
					o += "{\"name\":" + Quote(t.name) + ",\"description\":" + Quote(t.description) + ",\"input_schema\":" + t.schema;
					if (i + 1 == a_tools.size()) {
						o += ",\"cache_control\":{\"type\":\"ephemeral\"}";  // the tools and system text are the same every call
					}
					o += "}";
				} else {
					// no "parameters" for a tool without any: Gemini refuses an object type with no properties
					const bool none = t.schema.find("\"properties\":{}") != std::string::npos;
					o += "{\"type\":\"function\",\"function\":{\"name\":" + Quote(t.name) + ",\"description\":" + Quote(t.description) +
					     (none ? std::string() : ",\"parameters\":" + t.schema) + "}}";
				}
			}
			return o + "]";
		}

		// args text -> a JSON object (Anthropic's tool_use input); bad JSON becomes {}
		std::string ArgsObject(const std::string& a_args)
		{
			try {
				const auto v = ess::json::Parse(a_args.empty() ? "{}" : a_args);
				if (v.type == Value::Type::kObject) {
					return ess::json::Write(v);
				}
			} catch (...) {
			}
			return "{}";
		}

		// Only the newest pictures go along: the whole chat is sent again every time, and each picture costs as much as a
		// few pages of text. A message's pictures: sent (true) or only mentioned.
		constexpr std::size_t kPicturesSent = 3;
		std::vector<bool>     PicturesSent(const std::vector<Message>& a_msgs, bool a_pictures)
		{
			std::vector<bool> out(a_msgs.size(), false);
			std::size_t       n = 0;
			for (std::size_t i = a_msgs.size(); a_pictures && i-- > 0;) {
				if (!a_msgs[i].pictures.empty() && n < kPicturesSent) {
					out[i] = true;
					n += a_msgs[i].pictures.size();
				}
			}
			return out;
		}
		std::string PictureText(const Message& a_m, bool a_sent, bool a_pictures)
		{
			return a_m.pictures.empty() || a_sent ? a_m.text
			       : a_pictures                   ? a_m.text + "\n(the picture is not attached any more: view_picture shows it again)"
			                                      : a_m.text + "\n(the picture could NOT be shown: this AI model does not take pictures. Tell the user; a model "
			                                                   "that can look at pictures is needed for it. Go on with look_around and the other tools.)";
		}

		std::string OpenAIBody(const Settings& a_s, const std::string& a_system, const std::vector<Message>& a_msgs,
			const std::vector<Tool>& a_tools, bool a_pictures)
		{
			const auto  sent = PicturesSent(a_msgs, a_pictures);
			std::string shown;  // tool answers are text only here: their pictures follow in a user message
			std::string m = "[{\"role\":\"system\",\"content\":" + Quote(a_system) + "}";
			auto flush = [&] {
				if (!shown.empty()) {
					m += ",{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":\"(the picture(s) view_picture was asked for)\"}" + shown + "]}";
					shown.clear();
				}
			};
			for (std::size_t n = 0; n < a_msgs.size(); ++n) {
				const auto& msg = a_msgs[n];
				if (msg.role == Message::Role::kUser || msg.role == Message::Role::kAssistant) {
					flush();
				}
				switch (msg.role) {
				case Message::Role::kUser:
					m += ",{\"role\":\"user\",\"content\":" + Quote(msg.text) + "}";
					break;
				case Message::Role::kAssistant:
					m += ",{\"role\":\"assistant\",\"content\":" + (msg.text.empty() && !msg.calls.empty() ? std::string("null") : Quote(msg.text));
					if (!msg.extra.empty()) {
						m += ",\"extra_content\":" + msg.extra;
					}
					if (!msg.calls.empty()) {
						m += ",\"tool_calls\":[";
						for (std::size_t i = 0; i < msg.calls.size(); ++i) {
							const auto& c = msg.calls[i];
							// the engine's own fields first (extra_content...), then the standard ones
							Value call = ess::json::Obj();
							if (!c.extra.empty()) {
								try {
									call = ess::json::Parse(c.extra);
								} catch (...) {
								}
							}
							call.o["id"] = ess::json::Str(c.id);
							call.o["type"] = ess::json::Str("function");
							Value fn = ess::json::Obj();
							fn.o["name"] = ess::json::Str(c.name);
							fn.o["arguments"] = ess::json::Str(c.args.empty() ? "{}" : c.args);
							call.o["function"] = fn;
							m += std::string(i ? "," : "") + ess::json::Write(call);
						}
						m += "]";
					}
					m += "}";
					break;
				case Message::Role::kTool:
					m += ",{\"role\":\"tool\",\"tool_call_id\":" + Quote(msg.callId) + ",\"content\":" + Quote(PictureText(msg, sent[n], a_pictures)) + "}";
					for (const auto& p : msg.pictures) {
						if (sent[n]) {
							shown += ",{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:" + p.mime + ";base64," + p.data + "\"}}";
						}
					}
					break;
				default: break;
				}
			}
			flush();
			m += "]";
			std::string body = "{\"model\":" + Quote(a_s.model) + ",\"messages\":" + m;
			if (!a_tools.empty()) {
				body += ",\"tools\":" + ToolsJson(a_tools, Api::kOpenAI);
			}
			return body + "}";
		}

		std::string AnthropicBody(const Settings& a_s, const std::string& a_system, const std::vector<Message>& a_msgs,
			const std::vector<Tool>& a_tools, bool a_pictures)
		{
			const auto sent = PicturesSent(a_msgs, a_pictures);
			// content blocks per role; the same role twice in a row is one message
			std::vector<std::pair<std::string, std::vector<std::string>>> turns;
			auto add = [&](const char* a_role, std::string a_block) {
				if (turns.empty() || turns.back().first != a_role) {
					turns.push_back({ a_role, {} });
				}
				turns.back().second.push_back(std::move(a_block));
			};
			for (std::size_t n = 0; n < a_msgs.size(); ++n) {
				const auto& msg = a_msgs[n];
				switch (msg.role) {
				case Message::Role::kUser:
					add("user", "{\"type\":\"text\",\"text\":" + Quote(msg.text.empty() ? std::string("(empty)") : msg.text) + "}");
					break;
				case Message::Role::kAssistant:
					if (!msg.text.empty()) {
						add("assistant", "{\"type\":\"text\",\"text\":" + Quote(msg.text) + "}");
					}
					for (const auto& c : msg.calls) {
						add("assistant", "{\"type\":\"tool_use\",\"id\":" + Quote(c.id) + ",\"name\":" + Quote(c.name) +
						                     ",\"input\":" + ArgsObject(c.args) + "}");
					}
					if (msg.text.empty() && msg.calls.empty()) {
						add("assistant", "{\"type\":\"text\",\"text\":\"(no answer)\"}");
					}
					break;
				case Message::Role::kTool:
					{
						std::string content = Quote(msg.text.empty() ? std::string("(no output)") : PictureText(msg, sent[n], a_pictures));
						if (sent[n]) {
							content = "[{\"type\":\"text\",\"text\":" + content + "}";
							for (const auto& p : msg.pictures) {
								content += ",{\"type\":\"image\",\"source\":{\"type\":\"base64\",\"media_type\":" + Quote(p.mime) + ",\"data\":\"" + p.data + "\"}}";
							}
							content += "]";
						}
						add("user", "{\"type\":\"tool_result\",\"tool_use_id\":" + Quote(msg.callId) + ",\"content\":" + content + (msg.error ? ",\"is_error\":true" : "") + "}");
					}
					break;
				default: break;
				}
			}
			std::string m = "[";
			for (std::size_t i = 0; i < turns.size(); ++i) {
				m += std::string(i ? "," : "") + "{\"role\":\"" + turns[i].first + "\",\"content\":[";
				for (std::size_t k = 0; k < turns[i].second.size(); ++k) {
					m += (k ? "," : "") + turns[i].second[k];
				}
				m += "]}";
			}
			m += "]";
			std::string body = "{\"model\":" + Quote(a_s.model) + ",\"max_tokens\":" + std::to_string(a_s.maxTokens) +
			                   ",\"system\":[{\"type\":\"text\",\"text\":" + Quote(a_system) +
			                   ",\"cache_control\":{\"type\":\"ephemeral\"}}],\"messages\":" + m;
			if (!a_tools.empty()) {
				body += ",\"tools\":" + ToolsJson(a_tools, Api::kAnthropic);
			}
			return body + "}";
		}

		std::string ArgsText(const Value& a_v)
		{
			if (a_v.type == Value::Type::kString) {
				return a_v.s.empty() ? "{}" : a_v.s;
			}
			if (a_v.type == Value::Type::kObject) {
				return ess::json::Write(a_v);  // some local servers give an object, not text
			}
			return "{}";
		}

		// the engine's answer -> one assistant message; false with a_error when it cannot be read
		bool ParseAnswer(Api a_api, const std::string& a_body, Message& a_out, std::string& a_stop, std::string& a_error)
		{
			Value v;
			try {
				v = ess::json::Parse(a_body);
			} catch (const std::exception& e) {
				a_error = std::string(tr("could not read the AI engine's answer: ")) + e.what();
				return false;
			}
			a_out.role = Message::Role::kAssistant;
			static int counter = 0;
			if (a_api == Api::kAnthropic) {
				a_stop = v.str("stop_reason");
				const auto* content = v.get("content");
				if (!content || content->type != Value::Type::kArray) {
					a_error = tr("the AI engine's answer has no content");
					return false;
				}
				for (const auto& b : content->a) {
					const auto type = b.str("type");
					if (type == "text") {
						a_out.text += (a_out.text.empty() ? "" : "\n") + b.str("text");
					} else if (type == "tool_use") {
						ToolCall c;
						c.id = b.str("id");
						c.name = b.str("name");
						if (const auto* in = b.get("input")) {
							c.args = ArgsText(*in);
						}
						a_out.calls.push_back(std::move(c));
					}
				}
				return true;
			}
			const auto* choices = v.get("choices");
			if (!choices || choices->type != Value::Type::kArray || choices->a.empty()) {
				a_error = tr("the AI engine's answer has no choices");
				if (const auto* e = v.get("error")) {
					a_error += ": " + (e->type == Value::Type::kString ? e->s : e->str("message"));
				}
				return false;
			}
			const auto& ch = choices->a.front();
			a_stop = ch.str("finish_reason");
			const auto* msg = ch.get("message");
			if (!msg) {
				a_error = tr("the AI engine's answer has no message");
				return false;
			}
			a_out.text = msg->str("content");
			if (const auto* ec = msg->get("extra_content"); ec && ec->type == Value::Type::kObject) {
				a_out.extra = ess::json::Write(*ec);
			}
			if (const auto* calls = msg->get("tool_calls"); calls && calls->type == Value::Type::kArray) {
				for (const auto& c : calls->a) {
					ToolCall t;
					{
						Value rest = c;  // everything but the standard fields, kept to send back
						rest.o.erase("id");
						rest.o.erase("type");
						rest.o.erase("function");
						rest.o.erase("index");
						if (rest.type == Value::Type::kObject && !rest.o.empty()) {
							t.extra = ess::json::Write(rest);
						}
					}
					t.id = c.str("id");
					if (t.id.empty()) {
						t.id = "call_" + std::to_string(++counter);
					}
					if (const auto* fn = c.get("function")) {
						t.name = fn->str("name");
						if (const auto* args = fn->get("arguments")) {
							t.args = ArgsText(*args);
						}
					}
					a_out.calls.push_back(std::move(t));
				}
			}
			return true;
		}
	}

	Chat::~Chat()
	{
		stop();
		if (_thread.joinable()) {
			_thread.join();
		}
	}

	void Chat::send(const std::string& a_text, std::function<std::string()> a_system)
	{
		if (_busy) {
			return;
		}
		if (_thread.joinable()) {
			_thread.join();
		}
		{
			std::lock_guard l(_m);
			Message m;
			m.role = Message::Role::kUser;
			m.text = a_text;
			_messages.push_back(std::move(m));
			_status = tr("Thinking...");
		}
		++_revision;
		_stop = false;
		_busy = true;
		_thread = std::thread([this, sys = a_system ? a_system() : std::string()] { run(sys); });
	}

	void Chat::stop()
	{
		_stop = true;
		std::lock_guard l(_m);
		if (_approval.pending) {
			_approval.pending = false;
			_approvalAnswer.set_value(0);
		}
		for (auto& [fn, p] : _uiJobs) {
			p->set_value("stopped by the user");
		}
		_uiJobs.clear();
	}

	void Chat::clear()
	{
		stop();
		if (_thread.joinable()) {
			_thread.join();
		}
		std::lock_guard l(_m);
		_messages.clear();
		_status.clear();
		_allowAll = false;
		++_revision;
	}

	std::string Chat::status() const
	{
		std::lock_guard l(_m);
		return _status;
	}

	void Chat::read(const std::function<void(const std::vector<Message>&)>& a_fn) const
	{
		std::lock_guard l(_m);
		a_fn(_messages);
	}

	void Chat::note(const std::string& a_text, bool a_error)
	{
		std::lock_guard l(_m);
		Message m;
		m.role = Message::Role::kNote;
		m.text = a_text;
		m.error = a_error;
		_messages.push_back(std::move(m));
		++_revision;
	}

	bool Chat::approve(const std::string& a_what, const std::string& a_command)
	{
		std::future<int> f;
		{
			std::lock_guard l(_m);
			if (_stop) {
				return false;
			}
			if (_allowAll || !_settings.askBeforeChanges) {
				return true;
			}
			_approvalAnswer = std::promise<int>();
			f = _approvalAnswer.get_future();
			_approval = { true, a_what, a_command };
			_status = tr("Waiting for your OK...");
		}
		++_revision;
		const int a = f.get();
		std::lock_guard l(_m);
		_status = tr("Working...");
		if (a == 2) {
			_allowAll = true;
		}
		return a > 0 && !_stop;
	}

	Approval Chat::approval() const
	{
		std::lock_guard l(_m);
		return _approval;
	}

	void Chat::answer(int a_choice)
	{
		std::lock_guard l(_m);
		if (_approval.pending) {
			_approval.pending = false;
			_approvalAnswer.set_value(a_choice);
		}
		++_revision;
	}

	std::string Chat::runOnUi(std::function<std::string()> a_fn)
	{
		auto p = std::make_shared<std::promise<std::string>>();
		auto f = p->get_future();
		{
			std::lock_guard l(_m);
			if (_stop) {
				return "stopped by the user";
			}
			_uiJobs.push_back({ std::move(a_fn), p });
		}
		return f.get();
	}

	void Chat::pollUi()
	{
		for (;;) {
			std::pair<std::function<std::string()>, std::shared_ptr<std::promise<std::string>>> job;
			{
				std::lock_guard l(_m);
				if (_uiJobs.empty()) {
					break;
				}
				job = std::move(_uiJobs.front());
				_uiJobs.pop_front();
			}
			std::string r;
			try {
				r = job.first();
			} catch (const std::exception& e) {
				r = std::string("error: ") + e.what();
			}
			job.second->set_value(r);
		}
		if (!_busy && _thread.joinable()) {
			_thread.join();
		}
	}

	void Chat::run(std::string a_system)
	{
		std::string error;
		int         steps = 0;
		while (!_stop) {
			if (++steps > 40) {
				note(tr("Stopped after 40 steps without a final answer. Say \"go on\" to let it continue."), true);
				break;
			}
			if (!step(a_system, error)) {
				break;
			}
		}
		if (!error.empty()) {
			note(error, true);
		} else if (_stop) {
			note(tr("Stopped."), false);
		}
		{
			std::lock_guard l(_m);
			// every tool call needs an answer before the next message
			std::vector<std::pair<std::string, std::string>> missing;
			for (std::size_t i = 0; i < _messages.size(); ++i) {
				if (_messages[i].role != Message::Role::kAssistant) {
					continue;
				}
				for (const auto& c : _messages[i].calls) {
					bool answered = false;
					for (std::size_t k = i + 1; k < _messages.size() && !answered; ++k) {
						answered = _messages[k].role == Message::Role::kTool && _messages[k].callId == c.id;
					}
					if (!answered) {
						Message t;
						t.role = Message::Role::kTool;
						t.callId = c.id;
						t.toolName = c.name;
						t.text = "not run: stopped by the user";
						t.error = true;
						_messages.push_back(std::move(t));
					}
				}
			}
			_status.clear();
		}
		++_revision;
		_busy = false;
	}

	bool Chat::step(const std::string& a_system, std::string& a_error)
	{
		std::string body;
		bool        pictures = false;  // this request has some
		auto        build = [&] {
			std::lock_guard l(_m);
			const bool ok = _noPicturesFor.empty() || _noPicturesFor != _settings.model;
			pictures = ok && std::any_of(_messages.begin(), _messages.end(), [](const Message& m) { return !m.pictures.empty(); });
			body = _settings.api == Api::kAnthropic ? AnthropicBody(_settings, a_system, _messages, _tools, ok)
			                                         : OpenAIBody(_settings, a_system, _messages, _tools, ok);
			_status = tr("Thinking...");
		};
		build();
		++_revision;
		net::Response r;
		for (int attempt = 0;; ++attempt) {
			r = Send("POST", Endpoint(_settings, "chat"), HeadersFor(_settings), body, _stop, _settings.timeoutSeconds);
			if (pictures && !_stop && (r.status == 400 || r.status == 404 || r.status == 415 || r.status == 422)) {
				// a model that cannot look at pictures answers with an error: again without them
				Log("  the engine refused a request with a picture (HTTP " + std::to_string(r.status) + "): sent again without");
				const auto model = _settings.model;
				_noPicturesFor = model;
				build();
				auto again = Send("POST", Endpoint(_settings, "chat"), HeadersFor(_settings), body, _stop, _settings.timeoutSeconds);
				if (again.status != 200) {
					_noPicturesFor.clear();  // it was something else
				}
				r = std::move(again);
			}
			const bool busyServer = r.status == 429 || r.status == 529 || r.status == 503 || r.status == 502;
			if (!busyServer || attempt >= 3 || _stop) {
				break;
			}
			{
				std::lock_guard l(_m);
				_status = tr("The AI engine is busy, trying again...");
			}
			for (int i = 0; i < (attempt + 1) * 30 && !_stop; ++i) {
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
			}
		}
		if (_stop) {
			return false;
		}
		if (r.status != 200) {
			a_error = ErrorText(r) + tr("\n(asked ") + Endpoint(_settings, "chat") + ")";
			return false;
		}
		Message     answer;
		std::string stopReason;
		if (!ParseAnswer(_settings.api, r.body, answer, stopReason, a_error)) {
			return false;
		}
		const auto calls = answer.calls;
		{
			std::lock_guard l(_m);
			_messages.push_back(answer);
		}
		++_revision;
		if (calls.empty()) {
			if (stopReason == "length" || stopReason == "max_tokens") {
				note(tr("The answer was cut off (too long). Say \"go on\" to get the rest."), false);
			}
			return false;
		}
		for (const auto& c : calls) {
			if (_stop) {
				return false;
			}
			{
				std::lock_guard l(_m);
				_status = tr("Running ") + c.name + "...";
			}
			++_revision;
			Message t;
			t.role = Message::Role::kTool;
			t.callId = c.id;
			t.toolName = c.name;
			try {
				Log("tool " + c.name + " " + c.args.substr(0, 1000));
				_attached.clear();
				t.text = _exec ? _exec(c, t.shown, t.error) : "no tools";
				t.pictures = std::move(_attached);
				_attached.clear();
				Log("  -> " + std::string(t.error ? "FAILED " : "") + std::to_string(t.text.size()) + " chars: " + t.text.substr(0, 400));
			} catch (const std::exception& e) {
				t.text = std::string("error: ") + e.what();
				t.error = true;
			}
			std::lock_guard l(_m);
			_messages.push_back(std::move(t));
			++_revision;
		}
		return true;
	}

	std::vector<std::string> Chat::ListModels(const Settings& a_settings, std::string& a_error)
	{
		std::vector<std::string> out;
		std::atomic<bool>        never{ false };
		auto h = HeadersFor(a_settings);
		h.erase(h.begin());  // no body
		const auto r = Send("GET", Endpoint(a_settings, "models"), h, "", never, 30);
		if (r.status != 200) {
			a_error = ErrorText(r) + tr("\n(asked ") + Endpoint(a_settings, "models") + ")";
			return out;
		}
		try {
			const auto v = ess::json::Parse(r.body);
			const Value* list = v.get("data");
			if (!list) {
				list = v.get("models");
			}
			if (list && list->type == Value::Type::kArray) {
				for (const auto& m : list->a) {
					auto id = m.str("id");
					if (id.empty()) {
						id = m.str("name");
					}
					if (id.rfind("models/", 0) == 0) {
						id = id.substr(7);  // Gemini
					}
					if (!id.empty()) {
						out.push_back(id);
					}
				}
			}
		} catch (const std::exception& e) {
			a_error = e.what();
		}
		std::sort(out.begin(), out.end());
		if (out.empty() && a_error.empty()) {
			a_error = tr("the engine listed no models");
		}
		return out;
	}
}
