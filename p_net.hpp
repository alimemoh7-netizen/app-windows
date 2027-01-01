// جزء من مفسر Pristern، يُضمّن من pristern.cpp
// ---------- الشبكة: أساس مكتبات socket و urllib.request و http.server و smtplib ----------
// مقابس ويندوز تحمل وقت التشغيل من ws2_32.dll؛ الويب والبريد بأداة curl المرفقة مع ويندوز

namespace net {

#ifdef _WIN32
typedef unsigned long long Socket;
struct Address { unsigned short family; unsigned char port[2]; unsigned char ip[4]; char zero[8]; };
struct Info { int ai_flags, ai_family, ai_socktype, ai_protocol; size_t ai_addrlen; char* ai_canonname; Address* ai_addr; Info* ai_next; };
struct Set { unsigned count; Socket list[64]; };
struct Time { long seconds, micro; };
#define NET_API(result, name, args) \
    result(__stdcall* name##_ptr) args = nullptr; \
    template <class... A> result ws_##name(A... a) { pg::need(name##_ptr, "ws2_32.dll", #name); return name##_ptr(a...); }
NET_API(int, WSAStartup, (unsigned short, void*))
NET_API(Socket, socket, (int, int, int))
NET_API(int, connect, (Socket, const void*, int))
NET_API(int, bind, (Socket, const void*, int))
NET_API(int, listen, (Socket, int))
NET_API(Socket, accept, (Socket, void*, int*))
NET_API(int, send, (Socket, const char*, int, int))
NET_API(int, recv, (Socket, char*, int, int))
NET_API(int, closesocket, (Socket))
NET_API(int, select, (int, Set*, Set*, Set*, const Time*))
NET_API(int, setsockopt, (Socket, int, int, const char*, int))
NET_API(int, getsockopt, (Socket, int, int, char*, int*))
NET_API(int, getsockname, (Socket, void*, int*))
NET_API(int, ioctlsocket, (Socket, long, unsigned long*))
NET_API(int, getaddrinfo, (const char*, const char*, const Info*, Info**))
NET_API(void, freeaddrinfo, (Info*))
#undef NET_API
const Socket none = ~0ULL;
void start() {
    static bool done = false;
    if (done) return;
    char data[600];
    if (ws_WSAStartup((unsigned short)0x0202, (void*)data) != 0) throw runtime_error("cannot start the network");
    done = true;
}
void closeSocket(Socket s) { ws_closesocket(s); }
// ينتظر حتى يصبح المقبس جاهزا. 0 انتهت المهلة
int ready(Socket s, bool write, double seconds) {
    Set set{1, {s}}, failed{1, {s}};
    Time t{(long)seconds, (long)((seconds - (long)seconds) * 1000000)};
    return ws_select(0, write ? (Set*)nullptr : &set, write ? &set : (Set*)nullptr, write ? &failed : (Set*)nullptr,
                     seconds < 0 ? (const Time*)nullptr : (const Time*)&t);
}
void blocking(Socket s, bool on) { unsigned long mode = on ? 0 : 1; ws_ioctlsocket(s, (long)0x8004667E, &mode); }
int connectError(Socket s) { int e = 0, n = sizeof e; ws_getsockopt(s, 0xFFFF, 0x1007, (char*)&e, &n); return e; }
void reuse(Socket) {}                       // على ويندوز يسمح SO_REUSEADDR بسرقة المنفذ، فلا نضبطه
const int sendFlags = 0;
#else
typedef int Socket;
typedef sockaddr_in Address;
typedef addrinfo Info;
const Socket none = -1;
void start() {}
void closeSocket(Socket s) { ::close(s); }
int ready(Socket s, bool write, double seconds) {
    pollfd p{s, (short)(write ? POLLOUT : POLLIN), 0};
    return ::poll(&p, 1, seconds < 0 ? -1 : (int)(seconds * 1000));
}
void blocking(Socket s, bool on) { int f = fcntl(s, F_GETFL, 0); fcntl(s, F_SETFL, on ? f & ~O_NONBLOCK : f | O_NONBLOCK); }
int connectError(Socket s) { int e = 0; socklen_t n = sizeof e; getsockopt(s, SOL_SOCKET, SO_ERROR, &e, &n); return e; }
void reuse(Socket s) { int on = 1; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on); }
const int sendFlags = MSG_NOSIGNAL;
Socket ws_socket(int a, int b, int c) { return ::socket(a, b, c); }
int ws_connect(Socket s, const void* a, int n) { return ::connect(s, (const sockaddr*)a, n); }
int ws_bind(Socket s, const void* a, int n) { return ::bind(s, (const sockaddr*)a, n); }
int ws_listen(Socket s, int n) { return ::listen(s, n); }
Socket ws_accept(Socket s, void* a, int* n) { return ::accept(s, (sockaddr*)a, (socklen_t*)n); }
int ws_send(Socket s, const char* p, int n, int flags) { return (int)::send(s, p, n, flags); }
int ws_recv(Socket s, char* p, int n, int flags) { return (int)::recv(s, p, n, flags); }
int ws_getsockname(Socket s, void* a, int* n) { return ::getsockname(s, (sockaddr*)a, (socklen_t*)n); }
int ws_getaddrinfo(const char* h, const char* p, const Info* hints, Info** out) { return ::getaddrinfo(h, p, hints, out); }
void ws_freeaddrinfo(Info* i) { ::freeaddrinfo(i); }
#endif

struct Connection { Socket socket; double timeout; };
map<long long, Connection> connections;
long long connectionCount = 0;

Connection& find(const Value& v) {
    auto it = connections.find(v.asNumber());
    if (it == connections.end()) throw runtime_error("the socket is closed");
    return it->second;
}
long long keep(Socket s, double timeout) {
    if (connections.size() >= 60) { closeSocket(s); throw runtime_error("too many open sockets: close them"); }
    connections[++connectionCount] = {s, timeout};
    return connectionCount;
}

// عنوان IPv4 من اسم أو أرقام
Address address(const string& host, long long port) {
    if (port < 0 || port > 65535) throw runtime_error("the port must be from 0 to 65535");
    start();
    Address result{};
    if (host.empty()) {
#ifdef _WIN32
        result.family = 2;
#else
        result.sin_family = AF_INET;
#endif
    } else {
        Info hints{};
        hints.ai_family = 2;                        // AF_INET في النظامين
        hints.ai_socktype = 1;
        Info* found = nullptr;
        if (ws_getaddrinfo(host.c_str(), (const char*)nullptr, (const Info*)&hints, &found) != 0 || !found)
            throw runtime_error("unknown host: " + host);
        memcpy(&result, (const void*)found->ai_addr, sizeof result);
        ws_freeaddrinfo(found);
    }
    unsigned char* bytes =
#ifdef _WIN32
        result.port;
#else
        (unsigned char*)&result.sin_port;
#endif
    bytes[0] = (unsigned char)(port >> 8);
    bytes[1] = (unsigned char)port;
    return result;
}

long long connectTo(const string& host, long long port, double timeout) {
    Address a = address(host.empty() ? "127.0.0.1" : host, port);
    Socket s = ws_socket(2, 1, 0);
    if (s == none) throw runtime_error("cannot create a socket");
    blocking(s, false);
    bool ok = ws_connect(s, (const void*)&a, (int)sizeof a) == 0;
    if (!ok) ok = ready(s, true, timeout < 0 ? 30 : timeout) > 0 && connectError(s) == 0;
    if (!ok) { closeSocket(s); throw runtime_error("cannot connect to " + host + ":" + to_string(port)); }
    blocking(s, true);
    return keep(s, timeout);
}

long long listenOn(const string& host, long long port, long long backlog) {
    Address a = address(host, port);
    Socket s = ws_socket(2, 1, 0);
    if (s == none) throw runtime_error("cannot create a socket");
    reuse(s);
    if (ws_bind(s, (const void*)&a, (int)sizeof a) != 0 || ws_listen(s, (int)max(1LL, min(100LL, backlog))) != 0) {
        closeSocket(s);
        throw runtime_error("cannot listen on port " + to_string(port) + " (is it already used?)");
    }
    return keep(s, -1);
}

void waitFor(Connection& c, bool write) {
    if (ready(c.socket, write, c.timeout) == 0) throw runtime_error("timed out");
}

void sendAll(Connection& c, const string& data) {
    for (size_t at = 0; at < data.size();) {
        waitFor(c, true);
        int n = ws_send(c.socket, data.data() + at, (int)min<size_t>(data.size() - at, 65536), sendFlags);
        if (n <= 0) throw runtime_error("the connection is closed");
        at += n;
    }
}

string receive(Connection& c, size_t most) {
    waitFor(c, false);
    string chunk(min<size_t>(most, 65536), '\0');
    int n = ws_recv(c.socket, &chunk[0], (int)chunk.size(), 0);
    if (n < 0) throw runtime_error("the connection is broken");
    chunk.resize(n);
    return chunk;
}

string lower(string s) { for (char& c : s) c = (char)tolower((unsigned char)c); return s; }
string trim(const string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == string::npos ? "" : s.substr(a, b - a + 1);
}

Value headerList(const string& block) {            // أسطر "اسم: قيمة" بعد السطر الأول
    vector<Value> out;
    istringstream lines(block);
    string line;
    getline(lines, line);
    while (getline(lines, line)) {
        size_t colon = line.find(':');
        if (colon == string::npos) continue;
        out.push_back(Value::List({Value(trim(line.substr(0, colon))), Value(trim(line.substr(colon + 1)))}));
        if (out.size() >= 200) break;
    }
    return Value::List(out);
}

// طلب HTTP يصل إلى الخادم: [الأمر، المسار، الإصدار، الترويسات، المحتوى]، أو قائمة فارغة
Value readRequest(Connection& c) {
    string data;
    size_t end;
    double saved = c.timeout;
    c.timeout = 10;
    struct Restore { Connection& c; double t; ~Restore() { c.timeout = t; } } restore{c, saved};
    while ((end = data.find("\r\n\r\n")) == string::npos) {
        if (data.size() > 65536) return Value::List({});
        string more = receive(c, 65536);
        if (more.empty()) return Value::List({});
        data += more;
    }
    string head = data.substr(0, end), body = data.substr(end + 4);
    istringstream first(head.substr(0, head.find("\r\n")));
    string method, path, version;
    first >> method >> path >> version;
    if (path.empty() || path[0] != '/') return Value::List({});
    Value headers = headerList(head);
    size_t length = 0;
    for (const Value& h : *headers.items)
        if (lower((*h.items)[0].show()) == "content-length") length = strtoull((*h.items)[1].show().c_str(), nullptr, 10);
    if (length > 2000000) return Value::List({});
    while (body.size() < length) {
        string more = receive(c, 65536);
        if (more.empty()) break;
        body += more;
    }
    if (body.size() > length) body.resize(length);
    return Value::List({Value(method), Value(path), Value(version), headers, formats::byteList(body)});
}

string percentDecode(const string& s, bool plus) {
    string r;
    for (size_t k = 0; k < s.size(); k++) {
        if (s[k] == '%' && k + 2 < s.size() && isxdigit((unsigned char)s[k + 1]) && isxdigit((unsigned char)s[k + 2])) {
            r += (char)strtol(s.substr(k + 1, 2).c_str(), nullptr, 16);
            k += 2;
        } else r += plus && s[k] == '+' ? ' ' : s[k];
    }
    return r;
}
string percentEncode(const string& s, const string& safe, bool plus) {
    string r;
    for (unsigned char c : s) {
        if (isalnum(c) && c < 128) r += (char)c;
        else if (c && (strchr("_.-~", c) || safe.find((char)c) != string::npos)) r += (char)c;
        else if (plus && c == ' ') r += '+';
        else { char b[4]; snprintf(b, sizeof b, "%%%02X", c); r += b; }
    }
    return r;
}

// يخدم ملفا من المجلد، ولا يخرج منه. يعيد رمز الرد
long long serveFile(Connection& c, const string& root, const string& url, bool headOnly) {
    namespace fs = std::filesystem;
    auto reply = [&](int code, const string& status, const string& type, const string& body, const string& extra = "") {
        sendAll(c, "HTTP/1.0 " + to_string(code) + " " + status + "\r\nContent-Type: " + type + "\r\nContent-Length: " +
                       to_string(body.size()) + "\r\n" + extra + "Connection: close\r\n\r\n" + (headOnly ? "" : body));
        return (long long)code;
    };
    string path = percentDecode(url.substr(0, url.find_first_of("?#")), false);
    string clean, part;
    for (char ch : path + "/")
        if (ch == '/' || ch == '\\') {
            if (part == ".." || part.find(':') != string::npos) return reply(404, "Not Found", "text/plain", "not found");
            if (!part.empty() && part != ".") clean += (clean.empty() ? "" : "/") + part;
            part.clear();
        } else part += ch;
    fs::path target = fs::u8path(root.empty() ? "." : root);
    if (!clean.empty()) target /= fs::u8path(clean);
    error_code failed;
    if (fs::is_directory(target, failed)) {
        if (path.empty() || path.back() != '/')
            return reply(301, "Moved Permanently", "text/plain", "", "Location: " + percentEncode(path, "/", false) + "/\r\n");
        if (fs::is_regular_file(target / "index.html", failed)) target /= "index.html";
        else {
            vector<string> names;
            for (fs::directory_iterator it(target, failed), end; !failed && it != end; it.increment(failed))
                names.push_back(it->path().filename().u8string() + (it->is_directory() ? "/" : ""));
            sort(names.begin(), names.end());
            auto html = [](const string& s) {
                string r;
                for (char ch : s) r += ch == '&' ? "&amp;" : ch == '<' ? "&lt;" : ch == '>' ? "&gt;" : ch == '"' ? "&quot;" : string(1, ch);
                return r;
            };
            string page = "<!DOCTYPE html><meta charset=\"utf-8\"><title>" + html(path) + "</title><h1>" + html(path) + "</h1><ul>";
            for (const string& n : names) page += "<li><a href=\"" + percentEncode(n, "/", false) + "\">" + html(n) + "</a></li>";
            return reply(200, "OK", "text/html; charset=utf-8", page + "</ul>");
        }
    }
    if (!fs::is_regular_file(target, failed)) return reply(404, "Not Found", "text/plain", "not found");
    static const map<string, string> types = {
        {".html", "text/html; charset=utf-8"}, {".htm", "text/html; charset=utf-8"}, {".css", "text/css"}, {".js", "text/javascript"},
        {".json", "application/json"}, {".txt", "text/plain; charset=utf-8"}, {".ptn", "text/plain; charset=utf-8"},
        {".png", "image/png"}, {".jpg", "image/jpeg"}, {".jpeg", "image/jpeg"}, {".gif", "image/gif"}, {".svg", "image/svg+xml"},
        {".pdf", "application/pdf"}, {".mp3", "audio/mpeg"}, {".wav", "audio/wav"}, {".mp4", "video/mp4"}, {".zip", "application/zip"}};
    auto type = types.find(lower(target.extension().u8string()));
    return reply(200, "OK", type == types.end() ? "application/octet-stream" : type->second, readBytes(target));
}

// ----- curl -----
string curlText(const string& s) {                     // قيمة داخل ملف إعدادات curl
    string r = "\"";
    for (unsigned char c : s) {
        if (c == '\r' || c == '\n' || c == 0) throw runtime_error("a line break is not allowed here");
        if (c == '"' || c == '\\') r += '\\';
        r += (char)c;
    }
    return r + "\"";
}

struct Folder {
    filesystem::path path;
    Folder() {
        path = filesystem::temp_directory_path() / ("pristern_net_" + to_string(random_device{}()));
        filesystem::create_directories(path);
    }
    ~Folder() { error_code e; filesystem::remove_all(path, e); }
    filesystem::path file(const char* name) const { return path / name; }
    string name(const char* n) const { return file(n).generic_string(); }
};

int runCurl(const Folder& folder, const string& config) {
    ofstream(folder.file("config"), ios::binary) << config;
    cout << flush;
    string command = "curl -s -K \"" + folder.file("config").string() + "\"";
    return system(command.c_str());
}

void checkAddress(const string& url, initializer_list<const char*> schemes) {
    for (unsigned char c : url)
        if (c <= 32 || c == '"' || c == '\\') throw runtime_error("invalid character in the address (use urllib quote)");
    for (const char* s : schemes)
        if (url.rfind(s, 0) == 0) return;
    throw runtime_error(string("the address must start with ") + *schemes.begin());
}

// (الأمر، العنوان، الترويسات، المحتوى أو None، المهلة، ملف الحفظ) ← [الرمز، الترويسات، المحتوى]
Value request(const vector<Value>& a) {
    string method = a[0].show(), url = a[1].show(), output = a[5].show();
    checkAddress(url, {"http://", "https://"});
    for (char c : method)
        if (!isupper((unsigned char)c)) throw runtime_error("invalid request method");
    double timeout = a[4].type == Value::NONE ? 30 : max(1.0, min(600.0, a[4].asReal()));
    Folder folder;
    string config = "url = " + curlText(url) + "\nlocation\nmax-redirs = 10\nmax-time = " + to_string((int)ceil(timeout)) +
                    "\nmax-filesize = 100000000\ndump-header = " + curlText(folder.name("head")) + "\noutput = " + curlText(folder.name("body")) +
                    "\nproto = \"=http,https\"\nuser-agent = \"Pristern/2.5\"\n";
    for (const Value& h : *a[2].items)
        config += "header = " + curlText((*h.items)[0].show() + ": " + (*h.items)[1].show()) + "\n";
    if (a[3].type != Value::NONE) {
        ofstream(folder.file("data"), ios::binary) << compress::input(a[3]);
        config += "data-binary = " + curlText("@" + folder.name("data")) + "\n";
    }
    if (method == "HEAD") config += "head\n";
    else if (method != (a[3].type == Value::NONE ? "GET" : "POST")) config += "request = " + curlText(method) + "\n";
    if (runCurl(folder, config) != 0) throw runtime_error("cannot connect to " + url);
    auto content = [&](const char* name) {
        ifstream file(folder.file(name), ios::binary);
        return string(istreambuf_iterator<char>(file), istreambuf_iterator<char>());
    };
    string all = content("head"), block;
    for (size_t at = 0; at < all.size();) {           // آخر ترويسات بعد التحويلات
        size_t end = all.find("\r\n\r\n", at);
        if (end == string::npos) end = all.size();
        string one = all.substr(at, end - at);
        if (one.rfind("HTTP/", 0) == 0) block = one;
        at = end + 4;
    }
    size_t space = block.find(' ');
    long long status = space == string::npos ? 0 : atoll(block.c_str() + space);
    string body;
    if (!output.empty()) {
        if (status < 400) filesystem::copy_file(folder.file("body"), filesystem::u8path(output), filesystem::copy_options::overwrite_existing);
    } else {
        body = content("body");
        if (body.size() > 5000000) throw runtime_error("the page is too large; use urlretrieve");
    }
    return Value::List({Value(status), headerList(block), Value(body)});
}

string base64(const string& s) {
    static const char* set = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    string r;
    for (size_t k = 0; k < s.size(); k += 3) {
        unsigned n = (unsigned char)s[k] << 16;
        if (k + 1 < s.size()) n |= (unsigned char)s[k + 1] << 8;
        if (k + 2 < s.size()) n |= (unsigned char)s[k + 2];
        r += set[n >> 18];
        r += set[(n >> 12) & 63];
        r += k + 1 < s.size() ? set[(n >> 6) & 63] : '=';
        r += k + 2 < s.size() ? set[n & 63] : '=';
    }
    return r;
}
string encodedWords(const string& s) {               // ترويسة بحروف غير لاتينية (RFC 2047)
    if (all_of(s.begin(), s.end(), [](unsigned char c) { return c >= 32 && c < 127; })) return s;
    string r, piece;
    auto flush = [&]() {
        if (piece.empty()) return;
        if (!r.empty()) r += "\r\n ";
        r += "=?utf-8?B?" + base64(piece) + "?=";
        piece.clear();
    };
    for (size_t k = 0; k < s.size();) {
        size_t n = 1;
        while (k + n < s.size() && ((unsigned char)s[k + n] & 0xC0) == 0x80) n++;
        if (piece.size() + n > 42) flush();
        piece += s.substr(k, n);
        k += n;
    }
    flush();
    return r;
}
string mailbox(const string& s) {                    // "الاسم <a@b>" ← a@b
    size_t open = s.rfind('<'), close = s.rfind('>');
    string a = open != string::npos && close != string::npos && close > open ? s.substr(open + 1, close - open - 1) : trim(s);
    if (a.find('@') == string::npos || a.find_first_of(" \t\r\n<>\"") != string::npos)
        throw runtime_error("invalid email address: " + s);
    return a;
}

// (العنوان، وجوب التشفير، المستخدم، كلمة المرور، المرسل، المستلمون، الترويسات أو None، النص، النوع، المهلة)
Value mail(const vector<Value>& a) {
    string url = a[0].show(), user = a[2].show(), password = a[3].show(), body = a[7].show();
    checkAddress(url, {"smtp://", "smtps://"});
    Folder folder;
    string config = "url = " + curlText(url) + "\nmax-time = " + to_string((int)max(5.0, min(600.0, a[9].asReal()))) +
                    "\nmail-from = " + curlText("<" + mailbox(a[4].show()) + ">") + "\n";
    if (a[5].items->empty()) throw runtime_error("no recipients");
    for (const Value& to : *a[5].items) config += "mail-rcpt = " + curlText("<" + mailbox(to.show()) + ">") + "\n";
    if (a[1].truth()) config += "ssl-reqd\n";
    if (!user.empty()) config += "user = " + curlText(user + ":" + password) + "\n";
    string message;
    if (a[6].type == Value::NONE) {                  // رسالة جاهزة
        for (size_t k = 0; k < body.size(); k++) {
            if (body[k] == '\n' && (k == 0 || body[k - 1] != '\r')) message += '\r';
            message += body[k];
        }
    } else {
        char date[64];
        time_t now = time(nullptr);
        tm utc = *gmtime(&now);
        static const char* days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
        static const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        snprintf(date, sizeof date, "%s, %02d %s %d %02d:%02d:%02d +0000", days[utc.tm_wday], utc.tm_mday, months[utc.tm_mon],
                 utc.tm_year + 1900, utc.tm_hour, utc.tm_min, utc.tm_sec);
        message = "Date: " + string(date) + "\r\n";
        for (const Value& h : *a[6].items) {
            string name = (*h.items)[0].show(), value = (*h.items)[1].show();
            if (name.find_first_of("\r\n:") != string::npos || value.find_first_of("\r\n") != string::npos)
                throw runtime_error("a line break is not allowed in a mail header");
            size_t open = value.rfind('<');
            if ((lower(name) == "from" || lower(name) == "to" || lower(name) == "cc") && open != string::npos && open > 0)
                value = encodedWords(trim(value.substr(0, open))) + " " + value.substr(open);
            else value = encodedWords(value);
            message += name + ": " + value + "\r\n";
        }
        message += "MIME-Version: 1.0\r\nContent-Type: text/" + string(a[8].show() == "html" ? "html" : "plain") +
                   "; charset=\"utf-8\"\r\nContent-Transfer-Encoding: base64\r\n\r\n";
        string coded = base64(body);
        for (size_t k = 0; k < coded.size(); k += 76) message += coded.substr(k, 76) + "\r\n";
    }
    ofstream(folder.file("mail"), ios::binary) << message;
    config += "upload-file = " + curlText(folder.name("mail")) + "\n";
    int status = runCurl(folder, config);
    if (status != 0) throw runtime_error("the mail was not sent (check the server, the port, the user and the password)");
    return Value();
}
}  // namespace net

Value netCall(const string& name, const vector<Value>& a) {
    using namespace net;
    auto seconds = [](const Value& v) { return v.type == Value::NONE ? -1.0 : max(0.0, min(3600.0, v.asReal())); };
    if (name == "_sock_connect") return Value(connectTo(a[0].show(), a[1].asNumber(), seconds(a[2])));
    if (name == "_sock_listen") return Value(listenOn(a[0].show(), a[1].asNumber(), a[2].asNumber()));
    if (name == "_sock_accept") {                     // [المقبس، العنوان، المنفذ]
        Connection& c = find(a[0]);
        cout << flush;
        waitFor(c, false);
        Address from{};
        int size = sizeof from;
        Socket s = ws_accept(c.socket, (void*)&from, &size);
        if (s == none) throw runtime_error("cannot accept a connection");
        const unsigned char* ip;
        const unsigned char* port;
#ifdef _WIN32
        ip = from.ip;
        port = from.port;
#else
        ip = (const unsigned char*)&from.sin_addr;
        port = (const unsigned char*)&from.sin_port;
#endif
        string text = to_string(ip[0]) + "." + to_string(ip[1]) + "." + to_string(ip[2]) + "." + to_string(ip[3]);
        long long number = port[0] * 256 + port[1];
        return Value::List({Value(keep(s, c.timeout)), Value(text), Value(number)});
    }
    if (name == "_sock_port") {
        Connection& c = find(a[0]);
        Address mine{};
        int size = sizeof mine;
        ws_getsockname(c.socket, (void*)&mine, &size);
        const unsigned char* p =
#ifdef _WIN32
            mine.port;
#else
            (const unsigned char*)&mine.sin_port;
#endif
        return Value((long long)(p[0] * 256 + p[1]));
    }
    if (name == "_sock_timeout") { find(a[0]).timeout = seconds(a[1]); return Value(); }
    if (name == "_sock_send") {
        string data = compress::input(a[1]);
        sendAll(find(a[0]), data);
        return Value((long long)data.size());
    }
    if (name == "_sock_recv") {                       // (مقبس، أكبر عدد، أعد نصا)
        cout << flush;
        string data = receive(find(a[0]), (size_t)max(1LL, min(65536LL, a[1].asNumber())));
        return a[2].truth() ? Value(data) : formats::byteList(data);
    }
    if (name == "_sock_close") {
        auto it = connections.find(a[0].asNumber());
        if (it != connections.end()) { closeSocket(it->second.socket); connections.erase(it); }
        return Value();
    }
    if (name == "_http_read") { cout << flush; return readRequest(find(a[0])); }
    if (name == "_http_file") return Value(serveFile(find(a[0]), a[1].show(), a[2].show(), a[3].truth()));
    if (name == "_bytes_text") return Value(compress::input(a[0]));
    if (name == "_text_bytes") return formats::byteList(a[0].show());
    if (name == "_url_quote") return Value(percentEncode(a[0].show(), a[1].show(), a[2].truth()));
    if (name == "_url_unquote") return Value(percentDecode(a[0].show(), a[1].truth()));
    if (name == "_web_request") return request(a);
    if (name == "_web_mail") { cout << flush; return mail(a); }
    throw runtime_error("unknown function " + name);
}
