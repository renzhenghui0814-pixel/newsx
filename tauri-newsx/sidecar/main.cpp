#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <TORATstpXMdApi.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <float.h>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace TORALEV1API;

namespace {
std::string quote(const std::string& text) {
    std::ostringstream out;
    out << '"';
    for (size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = text[i];
        if (c == '"' || c == '\\') out << '\\' << c;
        else if (c >= 32) out << c;
    }
    out << '"';
    return out.str();
}

template <size_t N>
std::string narrow(const char (&value)[N]) {
    size_t size = 0;
    while (size < N && value[size]) ++size;
    while (size && value[size - 1] == ' ') --size;
    return std::string(value, size);
}

std::string utf8(const std::string& text) {
    if (text.empty()) return text;
    const int size = static_cast<int>(text.size());
    const int nchars = MultiByteToWideChar(936, 0, text.data(), size, NULL, 0);
    if (!nchars) return "";
    std::vector<wchar_t> wide(nchars);
    MultiByteToWideChar(936, 0, text.data(), size, &wide[0], nchars);
    const int nbytes = WideCharToMultiByte(CP_UTF8, 0, &wide[0], nchars, NULL, 0, NULL, NULL);
    std::string result(nbytes, '\0');
    if (nbytes) WideCharToMultiByte(CP_UTF8, 0, &wide[0], nchars, &result[0], nbytes, NULL, NULL);
    return result;
}

std::vector<std::string> split(const std::string& input, char delimiter) {
    std::istringstream stream(input);
    std::vector<std::string> result;
    std::string part;
    while (std::getline(stream, part, delimiter)) result.push_back(part);
    return result;
}

char exchange(const std::string& symbol) {
    const std::string prefix = symbol.substr(0, 2);
    return prefix == "SH" ? '1' : prefix == "SZ" ? '2' : prefix == "BJ" ? '4' : '\0';
}

bool numeric(double value) { return _finite(value) && value > 0 && value < 1e15; }

void number(std::ostream& out, double value) {
    if (numeric(value)) out << value;
    else out << "null";
}

void levels(std::ostream& out, const double* prices, const double* sizes) {
    out << '[';
    for (int i = 0; i < 5; ++i) {
        if (i) out << ',';
        out << '[';
        number(out, prices[i]);
        out << ',';
        number(out, sizes[i]);
        out << ']';
    }
    out << ']';
}

std::string serialize(const std::string& symbol, const CTORATstpMarketDataField& data) {
    const double bids[] = {data.BidPrice1, data.BidPrice2, data.BidPrice3, data.BidPrice4, data.BidPrice5};
    const double asks[] = {data.AskPrice1, data.AskPrice2, data.AskPrice3, data.AskPrice4, data.AskPrice5};
    const double bid_sizes[] = {double(data.BidVolume1), double(data.BidVolume2), double(data.BidVolume3), double(data.BidVolume4), double(data.BidVolume5)};
    const double ask_sizes[] = {double(data.AskVolume1), double(data.AskVolume2), double(data.AskVolume3), double(data.AskVolume4), double(data.AskVolume5)};
    std::ostringstream out;
    out.precision(15);
    out << "{\"symbol\":" << quote(symbol) << ",\"name\":" << quote(utf8(narrow(data.SecurityName)))
        << ",\"trading_day\":" << quote(narrow(data.TradingDay)) << ",\"price\":";
    number(out, data.LastPrice);
    out << ",\"change_percent\":";
    if (numeric(data.LastPrice) && numeric(data.PreClosePrice) && data.PreClosePrice < 1e10)
        out << (data.LastPrice / data.PreClosePrice - 1) * 100;
    else out << "null";
    out << ",\"turnover\":"; number(out, data.Turnover);
    out << ",\"volume\":"; number(out, double(data.Volume));
    out << ",\"open_price\":"; number(out, data.OpenPrice);
    out << ",\"close_price\":"; number(out, data.PreClosePrice);
    out << ",\"high_price\":"; number(out, data.HighestPrice);
    out << ",\"low_price\":"; number(out, data.LowestPrice);
    out << ",\"upper_limit\":"; number(out, data.UpperLimitPrice);
    out << ",\"lower_limit\":"; number(out, data.LowerLimitPrice);
    out << ",\"bids\":"; levels(out, bids, bid_sizes);
    out << ",\"asks\":"; levels(out, asks, ask_sizes);
    out << '}';
    return out.str();
}

class Feed : private CTORATstpXMdSpi {
public:
    Feed() : api_(NULL), logged_in_(false), stop_writer_(false), status_dirty_(false), generation_(0) {}

    void run() {
        std::thread writer(&Feed::publish, this);
        std::string line;
        while (std::getline(std::cin, line)) {
            const std::vector<std::string> fields = split(line, '\t');
            if (fields.empty()) continue;
            if (fields[0] == "configure") {
                stop();
                if (fields.size() >= 2 && !fields[1].empty()) {
                    start(fields[1], fields.size() >= 3 ? split(fields[2], ',') : std::vector<std::string>());
                } else {
                    report("idle");
                }
            } else if (fields.size() == 2 && (fields[0] == "add" || fields[0] == "remove")) {
                update_subscription(fields[1], fields[0] == "add");
            }
        }
        stop();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stop_writer_ = true;
            changed_.notify_one();
        }
        writer.join();
    }

private:
    void start(const std::string& front, const std::vector<std::string>& symbols) {
        fronts_ = split(front, ',');
        {
            std::lock_guard<std::mutex> lock(mutex_);
            watchlist_ = symbols;
        }
        api_ = CTORATstpXMdApi::CreateTstpXMdApi();
        if (!api_) { report("init-failed"); return; }
        api_->RegisterSpi(this);
        for (size_t i = 0; i < fronts_.size(); ++i) api_->RegisterFront(&fronts_[i][0]);
        report("connecting");
        api_->Init();
    }

    void stop() {
        if (api_) {
            api_->RegisterSpi(NULL);
            api_->Release();
            api_ = NULL;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        logged_in_ = false;
        pending_.clear();
        trading_day_.clear();
        ++generation_;
    }

    void update_subscription(const std::string& symbol, bool add) {
        if (symbol.size() != 8 || !exchange(symbol)) return;
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<std::string>::iterator found = std::find(watchlist_.begin(), watchlist_.end(), symbol);
        if (add && found == watchlist_.end()) watchlist_.push_back(symbol);
        else if (!add && found != watchlist_.end()) watchlist_.erase(found);
        else return;
        ++generation_;
        if (!add) pending_.erase(symbol);
        if (logged_in_ && subscribe(symbol, add) != 0) set_status("subscription-failed");
    }

    int subscribe(const std::string& symbol, bool add) {
        if (symbol.size() != 8 || !exchange(symbol)) return -1;
        char code[7] = {};
        std::memcpy(code, symbol.c_str() + 2, 6);
        char* codes[] = {code};
        return add ? api_->SubscribeMarketData(codes, 1, exchange(symbol))
                   : api_->UnSubscribeMarketData(codes, 1, exchange(symbol));
    }

    void report(const std::string& status) {
        std::lock_guard<std::mutex> lock(mutex_);
        set_status(status);
    }

    void set_status(const std::string& status) {
        status_ = status;
        status_dirty_ = true;
        changed_.notify_one();
    }

    void OnFrontConnected() override {
        report("logging-in");
        CTORATstpReqUserLoginField login = {};
        if (api_->ReqUserLogin(&login, 1) != 0) report("login-failed");
    }

    void OnFrontDisconnected(int) override {
        std::lock_guard<std::mutex> lock(mutex_);
        logged_in_ = false;
        set_status("disconnected");
    }

    void OnRspUserLogin(CTORATstpRspUserLoginField* login, CTORATstpRspInfoField* info, int) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (info && info->ErrorID != 0) { set_status("login-failed"); return; }
        if (login) update_day(narrow(login->TradingDay));
        logged_in_ = true;
        bool ok = true;
        for (size_t i = 0; i < watchlist_.size(); ++i)
            if (subscribe(watchlist_[i], true) != 0) ok = false;
        set_status(ok ? "subscribed" : "subscription-failed");
    }

    void OnRspSubMarketData(CTORATstpSpecificSecurityField*, CTORATstpRspInfoField* info) override {
        if (info && info->ErrorID != 0) report("subscription-failed");
    }

    void update_day(const std::string& day) {
        if (day.empty() || day <= trading_day_) return;
        trading_day_ = day;
        pending_.clear();
        ++generation_;
        status_dirty_ = true;
        changed_.notify_one();
    }

    void OnRtnMarketData(CTORATstpMarketDataField* data) override {
        if (!data) return;
        const std::string prefix = data->ExchangeID == '1' ? "SH" : data->ExchangeID == '2' ? "SZ" : data->ExchangeID == '4' ? "BJ" : "";
        if (prefix.empty()) return;
        const std::string symbol = prefix + narrow(data->SecurityID);
        std::lock_guard<std::mutex> lock(mutex_);
        if (std::find(watchlist_.begin(), watchlist_.end(), symbol) == watchlist_.end()) return;
        const std::string day = narrow(data->TradingDay);
        if (!day.empty() && day < trading_day_) return;
        update_day(day);
        pending_[symbol] = *data;
        changed_.notify_one();
    }

    void publish() {
        std::map<std::string, std::string> latest;
        unsigned long generation = 0;
        for (;;) {
            std::unique_lock<std::mutex> lock(mutex_);
            while (!stop_writer_ && !status_dirty_ && pending_.empty()) changed_.wait(lock);
            if (stop_writer_) return;
            if (!pending_.empty()) {
                const std::chrono::steady_clock::time_point due = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
                while (!stop_writer_ && changed_.wait_until(lock, due) != std::cv_status::timeout) {}
            }
            if (stop_writer_) return;
            std::map<std::string, CTORATstpMarketDataField> batch;
            batch.swap(pending_);
            const std::string status = status_;
            const std::string day = trading_day_;
            const bool notify = status_dirty_;
            status_dirty_ = false;
            if (generation_ != generation) { generation = generation_; latest.clear(); }
            lock.unlock();
            std::vector<std::string> changed;
            for (std::map<std::string, CTORATstpMarketDataField>::const_iterator it = batch.begin(); it != batch.end(); ++it) {
                const std::string row = serialize(it->first, it->second);
                if (latest[it->first] != row) {
                    latest[it->first] = row;
                    changed.push_back(row);
                }
            }
            if (changed.empty() && !notify) continue;
            std::cout << "{\"status\":" << quote(status) << ",\"trading_day\":" << quote(day) << ",\"quotes\":[";
            for (size_t i = 0; i < changed.size(); ++i) {
                if (i) std::cout << ',';
                std::cout << changed[i];
            }
            std::cout << "]}\n" << std::flush;
        }
    }

    CTORATstpXMdApi* api_;
    bool logged_in_;
    bool stop_writer_;
    bool status_dirty_;
    unsigned long generation_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<std::string> fronts_;
    std::vector<std::string> watchlist_;
    std::map<std::string, CTORATstpMarketDataField> pending_;
    std::string status_;
    std::string trading_day_;
};
}

int main() {
    Feed feed;
    feed.run();
    return 0;
}
