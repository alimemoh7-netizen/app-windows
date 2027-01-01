// جزء من مفسر Pristern، يُضمّن من pristern.cpp
Value cmoduleCall(const vector<Value>&);   // استدعاء دالة من مكتبة C/C++
// ---------- مكتبة re: نحول UTF-8 إلى حروف كاملة حتى تعمل مع العربية ----------
wstring wide(const string& s, size_t limit) {
    wstring out;
    for (size_t i = 0; i < s.size();) {
        unsigned c = (unsigned char)s[i++];
        int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (more) c &= 0x3F >> more;
        while (more-- && i < s.size()) c = (c << 6) | ((unsigned char)s[i++] & 0x3F);
        if (c > 0xFFFF && sizeof(wchar_t) == 2) {
            out += (wchar_t)(0xD800 + ((c - 0x10000) >> 10));
            c = 0xDC00 + ((c - 0x10000) & 0x3FF);
        }
        out += (wchar_t)c;
        if (out.size() > limit) throw runtime_error("text too large");
    }
    return out;
}

string narrow(const wstring& s) {
    string out;
    for (size_t i = 0; i < s.size(); i++) {
        unsigned c = s[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < s.size()) c = 0x10000 + ((c - 0xD800) << 10) + (s[++i] - 0xDC00);
        if (c < 0x80) out += (char)c;
        else {
            int more = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
            out += (char)(((0xFF00 >> (more + 1)) & 0xFF) | (c >> (6 * more)));
            while (more--) out += (char)(0x80 | ((c >> (6 * more)) & 0x3F));
        }
    }
    return out;
}

Value regexCall(const string& name, const vector<Value>& a) {
    for (const Value& v : a)
        if (v.type != Value::TEXT) throw runtime_error(name + " needs texts");
    wstring text = wide(a.back().text, 10000);
    try {
        wregex pattern(wide(a[0].text, 500));
        if (name == "re_test") return Value::Bool(regex_search(text, pattern));
        auto part = [](const wssub_match& m) { return Value(narrow(m.str())); };
        if (name == "re_find") {
            wsmatch m;
            vector<Value> groups;
            if (regex_search(text, m, pattern))
                for (size_t k = 0; k < m.size(); k++) groups.push_back(part(m[k]));
            return Value::List(groups);
        }
        if (name == "re_sub") {
            wstring given = wide(a[1].text, 10000), format;       // \1 تصبح $1
            for (size_t k = 0; k < given.size(); k++) {
                if (given[k] == L'\\' && k + 1 < given.size() && given[k + 1] >= L'0' && given[k + 1] <= L'9') format += L'$';
                else if (given[k] == L'$') format += L"$$";
                else format += given[k];
            }
            wstring result = regex_replace(text, pattern, format);
            if (result.size() > 100000) throw runtime_error("text too large");
            return Value(narrow(result));
        }
        vector<Value> out;
        size_t after = 0;
        for (wsregex_iterator it(text.begin(), text.end(), pattern), end; it != end; ++it) {
            const wsmatch& m = *it;
            if (name == "re_split") {
                if (!m.length()) continue;
                out.push_back(Value(narrow(text.substr(after, m.position() - after))));
                after = m.position() + m.length();
                for (size_t k = 1; k < m.size(); k++) out.push_back(part(m[k]));
            } else if (m.size() <= 2) out.push_back(part(m[m.size() - 1]));
            else {
                vector<Value> groups;
                for (size_t k = 1; k < m.size(); k++) groups.push_back(part(m[k]));
                out.push_back(tupleOf(groups));
            }
        }
        if (name == "re_split") out.push_back(Value(narrow(text.substr(after))));
        return Value::List(out);
    } catch (const regex_error&) {
        throw runtime_error("invalid or too complex pattern");
    }
}

// ---------- مكتبة os ----------
Value osCall(const string& name, const vector<Value>& a) {
    namespace fs = std::filesystem;
    vector<fs::path> paths;
    for (const Value& v : a) {
        if (v.type != Value::TEXT || v.text.empty()) throw runtime_error(name + " needs a file name");
        paths.push_back(fs::u8path(v.text));
    }
    try {
        if (name == "getcwd") return Value(fs::current_path().u8string());
        if (name == "path_join") return Value((paths[0] / paths[1]).generic_u8string());
        if (name == "path_exists") return Value::Bool(fs::exists(paths[0]));
        if (name == "is_dir") return Value::Bool(fs::is_directory(paths[0]));
        if (name == "file_size") return Value((long long)fs::file_size(paths[0]));
        if (name == "mkdir") { fs::create_directories(paths[0]); return Value(); }
        if (name == "rename_file") { fs::rename(paths[0], paths[1]); return Value(); }
        if (name == "remove_file") {            // ملف أو مجلد فارغ فقط
            if (!fs::remove(paths[0])) throw runtime_error("cannot open file " + a[0].text);
            return Value();
        }
        vector<string> names;
        for (const auto& entry : fs::directory_iterator(paths[0])) {
            names.push_back(entry.path().filename().u8string());
            if (names.size() > 100000) throw runtime_error("list too large");
        }
        sort(names.begin(), names.end());
        vector<Value> out;
        for (const string& n : names) out.push_back(Value(n));
        return Value::List(out);
    } catch (const fs::filesystem_error&) {
        throw runtime_error("cannot do this with the file: " + (a.empty() ? string(".") : a[0].text));
    }
}

// ---------- الإنترنت لمكتبة requests (بأداة curl المدمجة في Windows) ----------
Value httpGet(const Value& address, const Value* data = nullptr) {
    string url = address.show();
    if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0)
        throw runtime_error("the address must start with http:// or https://");
    for (unsigned char c : url)
        if (c <= 32 || c == '"' || c == '\\') throw runtime_error("invalid character in the address");
    namespace fs = std::filesystem;
    fs::path folder = fs::temp_directory_path() / ("pristern_web_" + to_string(random_device{}()));
    fs::create_directories(folder);
    // العنوان يكتب في ملف إعدادات حتى لا يصل إلى سطر الأوامر
    ofstream(folder / "config") << "url = \"" << url << "\"\noutput = \""
                                << (folder / "body").generic_string() << "\"\n";
    if (data) {                                  // البيانات في ملف أيضا
        ofstream(folder / "data", ios::binary) << data->show();
        ofstream(folder / "config", ios::app) << "data-binary = \"@" << (folder / "data").generic_string() << "\"\n";
    }
    cout << flush;
    string command = "curl -sSfL --max-time 20 -K \"" + (folder / "config").string() + "\"";
    int status = system(command.c_str());
    string body;
    {
        ifstream file(folder / "body", ios::binary);
        body.assign(istreambuf_iterator<char>(file), istreambuf_iterator<char>());
    }
    fs::remove_all(folder);
    if (status != 0) throw runtime_error("cannot download the address");
    if (body.size() > 1000000) throw runtime_error("the page is too large");
    return Value(body);
}

bool native(const string& name, const vector<Value>& a, Value& result) {
    auto need = [&](const string& module, size_t count) {
        if (!nativeModules.count(module)) return false;
        if (a.size() != count) throw runtime_error("wrong number of arguments for " + name);
        return true;
    };
    if ((name == "now" && need("time", 0)) || (name == "today" && need("time", 0))) {
        time_t t = time(nullptr);
        char buffer[40];
        strftime(buffer, sizeof buffer, name == "now" ? "%Y-%m-%d %H:%M:%S" : "%Y-%m-%d", localtime(&t));
        result = Value(string(buffer));
    } else if (name == "clock" && need("time", 0)) {
        result = Value::Real(chrono::duration<double>(chrono::system_clock::now().time_since_epoch()).count());
    } else if (name == "sleep" && need("time", 1)) {
        double seconds = a[0].asReal();
        if (seconds < 0 || seconds > 60) throw runtime_error("sleep takes 0 to 60 seconds");
        cout << flush;
        this_thread::sleep_for(chrono::duration<double>(seconds));
        result = Value();
    } else if (name == "to_json" && need("json", 1)) {
        result = Value(toJson(a[0]));
    } else if (name == "from_json" && need("json", 1)) {
        if (a[0].type != Value::TEXT) throw runtime_error("from_json needs a text");
        result = fromJson(a[0].text);
    } else if (name == "beep" && need("sound", 2)) {
        cout << '\a' << flush;
        result = Value();
    } else if (name == "http_post" && need("requests", 2)) {
        result = httpGet(a[0], &a[1]);
    } else if ((name.compare(0, 3, "re_") == 0) && nativeModules.count("re") &&
               (name == "re_test" || name == "re_find" || name == "re_findall" || name == "re_split" || name == "re_sub")) {
        need("re", name == "re_sub" ? 3 : 2);
        result = regexCall(name, a);
    } else if (((name == "listdir" && need("os", 1)) || (name == "mkdir" && need("os", 1)) ||
                (name == "remove_file" && need("os", 1)) || (name == "rename_file" && need("os", 2)) ||
                (name == "path_exists" && need("os", 1)) || (name == "is_dir" && need("os", 1)) ||
                (name == "file_size" && need("os", 1)) || (name == "getcwd" && need("os", 0)) ||
                (name == "path_join" && need("os", 2)))) {
        result = osCall(name, a);
    } else if ((name == "_sqlite_available" && need("_sqlite", 0)) || (name == "_sqlite_open" && need("_sqlite", 1)) ||
               (name == "_sqlite_close" && need("_sqlite", 1)) || (name == "_sqlite_script" && need("_sqlite", 2)) ||
               (name == "_sqlite_run" && need("_sqlite", 3))) {
        result = sqliteCall(name, a);
    } else if ((name == "_sys_argv" && need("_sys", 0)) ||
               (name == "_sys_platform" && need("_sys", 0)) ||
               (name == "_sys_exit" && need("_sys", 1)) ||
               (name == "_fs_copy" && need("_fs", 2)) ||
               (name == "_fs_makedirs" && need("_fs", 1)) ||
               (name == "_fs_inside" && need("_fs", 2)) ||
               (name == "_fs_disk_usage" && need("_fs", 1)) ||
               (name == "_zip_check" && need("_fs", 1)) ||
               (name == "_zip_list" && need("_fs", 1)) ||
               (name == "_zip_read" && need("_fs", 2)) ||
               (name == "_zip_extract" && need("_fs", 3)) ||
               (name == "_zip_write" && need("_fs", 4))) {
        result = filesCall(name, a);
    } else if ((name == "_img_new" && need("_img", 3)) ||
               (name == "_img_open" && need("_img", 1)) ||
               (name == "_img_close" && need("_img", 1)) ||
               (name == "_img_save" && need("_img", 2)) ||
               (name == "_img_size" && need("_img", 1)) ||
               (name == "_img_get" && need("_img", 3)) ||
               (name == "_img_put" && need("_img", 4)) ||
               (name == "_img_paste" && need("_img", 4)) ||
               (name == "_img_draw" && need("_img", 6)) ||
               (name == "_img_op" && need("_img", 3))) {
        result = pictureCall(name, a);
    } else if (name == "_setattr" && a.size() == 3) {      // يضيف حقلا إلى كائن
        if (a[0].type != Value::OBJECT || !a[0].keys) throw runtime_error("_setattr needs an object");
        size_t k = 0;
        for (; k < a[0].keys->size(); k++)
            if ((*a[0].keys)[k].text == a[1].show()) break;
        if (k == a[0].keys->size()) { a[0].keys->push_back(Value(a[1].show())); a[0].items->push_back(a[2]); }
        else (*a[0].items)[k] = a[2];
        result = Value();
    } else if ((name == "_struct_pack" && need("_struct", 2)) ||
               (name == "_struct_unpack" && need("_struct", 2)) ||
               (name == "_struct_size" && need("_struct", 1)) ||
               (name == "_bytes_read" && need("_struct", 1)) ||
               (name == "_bytes_write" && need("_struct", 2)) ||
               (name == "_pickle_dumps" && need("_pickle", 1)) ||
               (name == "_pickle_loads" && need("_pickle", 1)) ||
               (name == "_decimal" && need("_decimal_", 4)) ||
               (name == "_xml_parse" && need("_xml", 1)) ||
               (name == "_proc_run" && need("_proc", 5))) {
        result = formatsCall(name, a);
    } else if ((name == "_pg_surface" && need("_pg", 4)) ||
               (name == "_pg_load" && need("_pg", 1)) ||
               (name == "_pg_size" && need("_pg", 1)) ||
               (name == "_pg_free" && need("_pg", 1)) ||
               (name == "_pg_save" && need("_pg", 2)) ||
               (name == "_pg_fill" && need("_pg", 3)) ||
               (name == "_pg_draw" && need("_pg", 5)) ||
               (name == "_pg_blit" && need("_pg", 7)) ||
               (name == "_pg_get" && need("_pg", 3)) ||
               (name == "_pg_change" && need("_pg", 4)) ||
               (name == "_pg_text" && need("_pg", 3)) ||
               (name == "_pg_window" && need("_pg", 3)) ||
               (name == "_pg_title" && need("_pg", 1)) ||
               (name == "_pg_flip" && need("_pg", 1)) ||
               (name == "_pg_events" && need("_pg", 0)) ||
               (name == "_pg_post" && need("_pg", 5)) ||
               (name == "_pg_pressed" && need("_pg", 0)) ||
               (name == "_pg_mouse" && need("_pg", 0)) ||
               (name == "_pg_ticks" && need("_pg", 0)) ||
               (name == "_pg_delay" && need("_pg", 1)) ||
               (name == "_pg_sound" && need("_pg", 2)) ||
               (name == "_pg_quit" && need("_pg", 0))) {
        result = gameCall(name, a);
    } else if ((name == "_ppm_run" && need("_ppm", 2)) ||
               (name == "_ppm_python" && need("_ppm", 1)) ||
               (name == "_ppm_list" && need("_ppm", 0)) ||
               (name == "_ppm_index" && need("_ppm", 0))) {
        result = ppmCall(name, a);
    } else if ((name == "_z_compress" && need("_z", 2)) ||
               (name == "_z_decompress" && need("_z", 3)) ||
               (name == "_z_crc32" && need("_z", 1)) ||
               (name == "_z_adler32" && need("_z", 1)) ||
               (name == "_gz_write" && need("_z", 3)) ||
               (name == "_gz_read" && need("_z", 2)) ||
               (name == "_tar_list" && need("_tar", 1)) ||
               (name == "_tar_read" && need("_tar", 3)) ||
               (name == "_tar_extract" && need("_tar", 3)) ||
               (name == "_tar_write" && need("_tar", 3))) {
        result = compressCall(name, a);
    } else if ((name == "_sock_connect" && need("_net", 3)) ||
               (name == "_sock_listen" && need("_net", 3)) ||
               (name == "_sock_accept" && need("_net", 1)) ||
               (name == "_sock_port" && need("_net", 1)) ||
               (name == "_sock_timeout" && need("_net", 2)) ||
               (name == "_sock_send" && need("_net", 2)) ||
               (name == "_sock_recv" && need("_net", 3)) ||
               (name == "_sock_close" && need("_net", 1)) ||
               (name == "_http_read" && need("_net", 1)) ||
               (name == "_http_file" && need("_net", 4)) ||
               (name == "_bytes_text" && need("_net", 1)) ||
               (name == "_text_bytes" && need("_net", 1)) ||
               (name == "_url_quote" && need("_net", 3)) ||
               (name == "_url_unquote" && need("_net", 2)) ||
               (name == "_web_request" && need("_net", 6)) ||
               (name == "_web_mail" && need("_net", 10))) {
        result = netCall(name, a);
    } else if (name == "_ffi_call" && a.size() == 2) {
        result = cmoduleCall(a);
    } else if (name == "http_get" && need("requests", 1)) {
        result = httpGet(a[0]);
    } else if (name.rfind("cv_", 0) == 0 && nativeModules.count("opencv")) {
        result = imageCall(name, a);
    } else return false;
    return true;
}

