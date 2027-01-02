// xui_messages.cpp -- the signed-in player's messages on Xbox Live. Live runs one request at a time for a player: what
// the player asks for (a send, a delete, a chat opened) shows at once and waits its turn here, and between those the
// texts of the received messages are fetched, the newest first.
//
// Copyright (C) 2026 xquake contributors. GPL-2.0-or-later, as the Quake III Arena source code it is linked with.

#include "xui_messages.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <deque>
#include <optional>
#include <span>

#include <xodk/live/messages.hpp>

#include "xui_live.hpp"
#include "xui_local.hpp"

namespace xui::xbl {

namespace live = xodk::live;

namespace {

struct Request {
	enum class Work { SEND, MARK_READ, REMOVE, READ_TEXT } work = Work::READ_TEXT;
	uint32_t message = 0;
	std::vector<uint32_t> ownLines;        // SEND: the line of each player, in the order they are sent to
	std::vector<live::UserId> recipients;
	std::string text;
};

bool watching = false;
bool listed = false;
std::string problem;
uint32_t revision = 0;
uint32_t nextOwnLine = 1;
std::vector<ChatLine> lines;
std::deque<Request> queue;
std::optional<Request> running;
std::vector<uint32_t> known;      // the received messages told of already
std::vector<uint32_t> deleted;    // deleted here, though a list fetched before the delete may still hold them

constexpr uint64_t TICKS_A_SECOND = 10'000'000;
constexpr uint64_t SECONDS_TO_1970 = 11'644'473'600ULL;

uint64_t Now()
{
	return (static_cast<uint64_t>(std::time(nullptr)) + SECONDS_TO_1970) * TICKS_A_SECOND;
}

bool Holds(const std::vector<uint32_t> &numbers, uint32_t number)
{
	return std::find(numbers.begin(), numbers.end(), number) != numbers.end();
}

ChatLine *Find(uint32_t id, bool own)
{
	for (ChatLine &line : lines)
		if (line.id == id && line.own == own)
			return &line;
	return nullptr;
}

std::string Upper(std::string text)
{
	for (char &c : text)
		c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
	return text;
}

std::string Why(live::Result result)
{
	if (result == live::Result::SERVICE_NOT_GRANTED)
		return "THIS SERVICE HAS NO MESSAGES";
	return Upper(live::DescribeResult(result));
}

void ReadList()
{
	static std::array<live::Message, live::MAX_MESSAGES> messages;
	size_t count = live::GetMessages(0, messages);
	std::vector<ChatLine> now;
	std::vector<uint32_t> numbers;
	std::vector<std::string> senders;
	for (const live::Message &message : std::span(messages).first(count)) {
		numbers.push_back(message.id);
		// a request and an invitation are the friends list's to tell and to answer
		if (Holds(deleted, message.id) || message.kind == live::MessageKind::FRIEND_REQUEST || message.kind == live::MessageKind::INVITE)
			continue;
		ChatLine line;
		if (const ChatLine *before = Find(message.id, false)) {
			line = *before;
			line.unread = line.unread && !message.read;   // a mark still on its way is not undone
		} else {
			line.id = message.id;
			line.user = message.sender;
			line.gamertag = message.gamertag.data();
			line.time = message.sentTime;
			line.kind = message.hasText ? ChatLine::Kind::TEXT : message.hasVoice ? ChatLine::Kind::VOICE : ChatLine::Kind::OTHER;
			line.state = message.hasText ? ChatLine::State::WAITING : ChatLine::State::READY;
			line.unread = !message.read;
		}
		if (line.unread && !Holds(known, message.id))
			senders.push_back(line.gamertag);
		now.push_back(std::move(line));
	}
	for (ChatLine &line : lines)
		if (line.own)
			now.push_back(std::move(line));
	lines = std::move(now);
	known = std::move(numbers);
	std::erase_if(deleted, [](uint32_t message) { return !Holds(known, message); });
	revision++;

	if (senders.empty())
		return;
	bool oneSender = std::all_of(senders.begin(), senders.end(), [&](const std::string &s) { return s == senders[0]; });
	std::string many = std::to_string(senders.size()) + " MESSAGES";
	Arrived(Arrival::MESSAGE, senders.size() == 1 ? "MESSAGE FROM " + senders[0] : oneSender ? many + " FROM " + senders[0] : many);
}

void EndRequest(live::Result result)
{
	if (!running)
		return;
	Request request = std::move(*running);
	running.reset();
	switch (request.work) {
	case Request::Work::SEND: {
		std::string refused;
		for (size_t n = 0; n < request.ownLines.size(); n++) {
			ChatLine *line = Find(request.ownLines[n], true);
			if (!line)
				continue;
			live::Result reached = result == live::Result::SUCCESS ? live::GetMessageSendResult(0, n) : result;
			line->state = reached == live::Result::SUCCESS ? ChatLine::State::READY : ChatLine::State::FAILED;
			if (reached != live::Result::SUCCESS)
				refused += (refused.empty() ? "" : ", ") + line->gamertag;
		}
		if (result != live::Result::SUCCESS)
			SetNotice("MESSAGE NOT SENT: " + Why(result));
		else if (!refused.empty())
			SetNotice("MESSAGE NOT SENT TO " + refused);
		break;
	}
	case Request::Work::READ_TEXT:
		if (ChatLine *line = Find(request.message, false)) {
			static std::array<char, live::MESSAGE_TEXT_BYTES> text;
			bool have = result == live::Result::SUCCESS && live::GetMessageText(0, request.message, text);
			line->state = have ? ChatLine::State::READY : ChatLine::State::FAILED;
			if (have)
				line->text = text.data();
		}
		break;
	case Request::Work::MARK_READ:
		break;   // not marked: it shows as unread again at the next sign-in
	case Request::Work::REMOVE:
		// one that another title deleted first is gone as well
		if (result != live::Result::SUCCESS && result != live::Result::NOT_IN_LIST) {
			std::erase(deleted, request.message);
			SetNotice("MESSAGE NOT DELETED: " + Why(result));
			ReadList();
		}
		break;
	}
	revision++;
}

live::Result Start(const Request &request)
{
	switch (request.work) {
	case Request::Work::SEND: return live::SendTextMessage(0, request.recipients, request.text);
	case Request::Work::MARK_READ: return live::MarkMessageRead(0, request.message);
	case Request::Work::REMOVE: return live::DeleteMessage(0, request.message);
	default: return live::StartReadMessageText(0, request.message);
	}
}

void QueueMessage(Request::Work work, uint32_t message)
{
	Request request;
	request.work = work;
	request.message = message;
	queue.push_back(std::move(request));
}

}  // namespace

void StartMessages()
{
	StopMessages();
	live::Result result = live::WatchMessages(0);
	watching = result == live::Result::SUCCESS;
	if (!watching)
		problem = Why(result);
}

void StopMessages()
{
	if (watching)
		live::StopWatchingMessages(0);
	watching = listed = false;
	problem.clear();
	lines.clear();
	queue.clear();
	running.reset();
	known.clear();
	deleted.clear();
	revision++;
}

void MessagesEvent(const live::Event &event)
{
	if (!watching || event.port != 0)
		return;
	if (event.kind == live::EventKind::MESSAGES_REQUEST_DONE) {
		EndRequest(event.result);
	} else if (event.kind == live::EventKind::MESSAGES_CHANGED) {
		live::Result fetched = live::GetInboxResult(0);
		bool failed = fetched != live::Result::SUCCESS && fetched != live::Result::RUNNING;
		problem = failed ? Why(fetched) : std::string();
		if (failed) {
			revision++;
			return;
		}
		listed = true;
		ReadList();
	}
}

void StepMessages()
{
	if (!watching || running)
		return;
	if (!queue.empty()) {
		running = std::move(queue.front());
		queue.pop_front();
	} else {
		const ChatLine *newest = nullptr;
		for (const ChatLine &line : lines)
			if (!line.own && line.state == ChatLine::State::WAITING && (!newest || line.time > newest->time))
				newest = &line;
		if (!newest)
			return;
		running.emplace();
		running->message = newest->id;
	}
	live::Result result = Start(*running);
	if (result == live::Result::BUSY) {
		// the list is being fetched: the next frame asks again
		if (running->work != Request::Work::READ_TEXT)
			queue.push_front(std::move(*running));
		running.reset();
		return;
	}
	// one that asked nothing of the service has ended, as one that could not start
	if (result != live::Result::SUCCESS || live::GetMessagesRequestResult(0) != live::Result::RUNNING)
		EndRequest(result);
}

uint32_t MessagesRevision()
{
	return revision;
}

int UnreadMessages()
{
	return static_cast<int>(std::count_if(lines.begin(), lines.end(), [](const ChatLine &line) { return line.unread; }));
}

const std::string &MessagesProblem()
{
	return problem;
}

bool MessagesListed()
{
	return listed;
}

std::vector<Conversation> Conversations()
{
	std::vector<Conversation> rows;
	for (const ChatLine &line : lines) {
		auto row = std::find_if(rows.begin(), rows.end(), [&](const Conversation &c) { return c.user == line.user; });
		if (row == rows.end()) {
			rows.push_back(Conversation{line.user, line.gamertag, {}, 0, 0});
			row = rows.end() - 1;
		}
		row->unread += line.unread;
		if (line.time >= row->time) {
			row->time = line.time;
			row->preview = (line.own ? "YOU: " : "") + LineText(line);
			std::replace(row->preview.begin(), row->preview.end(), '\n', ' ');
		}
	}
	std::stable_sort(rows.begin(), rows.end(), [](const Conversation &a, const Conversation &b) { return a.time > b.time; });
	return rows;
}

std::vector<ChatLine> Chat(uint64_t user)
{
	std::vector<ChatLine> chat;
	std::copy_if(lines.begin(), lines.end(), std::back_inserter(chat), [&](const ChatLine &line) { return line.user == user; });
	std::stable_sort(chat.begin(), chat.end(), [](const ChatLine &a, const ChatLine &b) { return a.time < b.time; });
	return chat;
}

void SendMessage(const std::vector<std::pair<uint64_t, std::string>> &to, const std::string &text)
{
	if (to.empty() || text.empty())
		return;
	Request request;
	request.work = Request::Work::SEND;
	request.text = text;
	for (const auto &[user, gamertag] : to) {
		ChatLine line;
		line.id = nextOwnLine++;
		line.user = user;
		line.gamertag = gamertag;
		line.time = Now();
		line.own = true;
		line.state = ChatLine::State::WAITING;
		line.text = text;
		request.ownLines.push_back(line.id);
		request.recipients.push_back(user);
		lines.push_back(std::move(line));
	}
	queue.push_back(std::move(request));
	revision++;
}

void SendAgain(uint32_t ownLine)
{
	ChatLine *line = Find(ownLine, true);
	if (!line || line->state != ChatLine::State::FAILED)
		return;
	line->state = ChatLine::State::WAITING;
	line->time = Now();
	Request request;
	request.work = Request::Work::SEND;
	request.text = line->text;
	request.ownLines.push_back(line->id);
	request.recipients.push_back(line->user);
	queue.push_back(std::move(request));
	revision++;
}

void MarkChatRead(uint64_t user)
{
	for (ChatLine &line : lines) {
		if (line.user != user || !line.unread)
			continue;
		line.unread = false;
		QueueMessage(Request::Work::MARK_READ, line.id);
		revision++;
	}
}

void DeleteLine(const ChatLine &line)
{
	uint32_t id = line.id;
	bool own = line.own;
	if (!Find(id, own) || (own && line.state == ChatLine::State::WAITING))
		return;   // one being sent stays until the service has answered
	if (!own) {
		deleted.push_back(id);
		QueueMessage(Request::Work::REMOVE, id);
	}
	std::erase_if(lines, [&](const ChatLine &l) { return l.id == id && l.own == own; });
	revision++;
}

void DeleteChat(uint64_t user)
{
	for (const ChatLine &line : Chat(user))
		DeleteLine(line);
}

std::string FormatTime(uint64_t time)
{
	static const char *const MONTHS[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
	std::time_t then = static_cast<std::time_t>(time / TICKS_A_SECOND - SECONDS_TO_1970);
	std::time_t now = std::time(nullptr);
	std::tm at{}, today{};
	if (time < SECONDS_TO_1970 * TICKS_A_SECOND || !localtime_r(&then, &at) || !localtime_r(&now, &today))
		return {};
	char text[32];
	if (at.tm_year == today.tm_year && at.tm_yday == today.tm_yday)
		std::snprintf(text, sizeof(text), "%02d:%02d", at.tm_hour, at.tm_min);
	else
		std::snprintf(text, sizeof(text), "%d %s %02d:%02d", at.tm_mday, MONTHS[at.tm_mon % 12], at.tm_hour, at.tm_min);
	return text;
}

std::string LineText(const ChatLine &line)
{
	if (line.kind == ChatLine::Kind::VOICE)
		return "VOICE MESSAGE";
	if (line.kind == ChatLine::Kind::OTHER)
		return "MESSAGE FOR ANOTHER GAME";
	if (!line.own && line.state == ChatLine::State::WAITING)
		return "LOADING...";
	if (!line.own && line.state == ChatLine::State::FAILED)
		return "NOT LOADED";
	return line.text;
}

std::string LineState(const ChatLine &line)
{
	if (line.own && line.state == ChatLine::State::WAITING)
		return "SENDING...";
	if (line.own && line.state == ChatLine::State::FAILED)
		return "NOT SENT";
	return FormatTime(line.time);
}

}  // namespace xui::xbl
