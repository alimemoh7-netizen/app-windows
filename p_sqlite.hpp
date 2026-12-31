// جزء من مفسر Pristern، يُضمّن من pristern.cpp
// ---------- SQLite الحقيقية: مكتبة النظام تُحمّل وقت التشغيل (winsqlite3.dll جزء من Windows 10) ----------
#ifdef _WIN32
extern "C" void* pristernLoadLibrary(const char*) __asm__("LoadLibraryA");
extern "C" void* pristernFindSymbol(void*, const char*) __asm__("GetProcAddress");
#endif

struct SqliteApi {
    int (*open)(const char*, void**);
    int (*close)(void*);
    int (*prepare)(void*, const char*, int, void**, const char**);
    int (*step)(void*);
    int (*finalize)(void*);
    int (*exec)(void*, const char*, int (*)(void*, int, char**, char**), void*, char**);
    const char* (*errmsg)(void*);
    int (*changes)(void*);
    long long (*lastId)(void*);
    int (*autocommit)(void*);
    int (*paramCount)(void*);
    int (*paramIndex)(void*, const char*);
    const char* (*paramName)(void*, int);
    int (*bindNull)(void*, int);
    int (*bindInt)(void*, int, long long);
    int (*bindDouble)(void*, int, double);
    int (*bindText)(void*, int, const char*, int, void (*)(void*));
    int (*columnCount)(void*);
    const char* (*columnName)(void*, int);
    int (*columnType)(void*, int);
    long long (*columnInt)(void*, int);
    double (*columnDouble)(void*, int);
    const unsigned char* (*columnText)(void*, int);
    const void* (*columnBlob)(void*, int);
    int (*columnBytes)(void*, int);
};

const SqliteApi* sqliteApi() {             // nullptr إذا لم توجد المكتبة
    static SqliteApi api;
    static int state = 0;
    if (state) return state > 0 ? &api : nullptr;
    state = -1;
#ifdef _WIN32
    void* library = pristernLoadLibrary("winsqlite3.dll");
    auto find = [&](const char* n) { return pristernFindSymbol(library, n); };
#else
    void* library = dlopen("libsqlite3.so.0", RTLD_NOW);
    if (!library) library = dlopen("libsqlite3.dylib", RTLD_NOW);
    auto find = [&](const char* n) { return dlsym(library, n); };
#endif
    if (!library) return nullptr;
    bool all = true;
    auto take = [&](auto& slot, const char* n) {
        void* p = find(n);
        if (p) memcpy(&slot, &p, sizeof p);
        else all = false;
    };
    take(api.open, "sqlite3_open");                 take(api.close, "sqlite3_close");
    take(api.prepare, "sqlite3_prepare_v2");        take(api.step, "sqlite3_step");
    take(api.finalize, "sqlite3_finalize");         take(api.exec, "sqlite3_exec");
    take(api.errmsg, "sqlite3_errmsg");             take(api.changes, "sqlite3_changes");
    take(api.lastId, "sqlite3_last_insert_rowid");  take(api.autocommit, "sqlite3_get_autocommit");
    take(api.paramCount, "sqlite3_bind_parameter_count");
    take(api.paramIndex, "sqlite3_bind_parameter_index");
    take(api.paramName, "sqlite3_bind_parameter_name");
    take(api.bindNull, "sqlite3_bind_null");        take(api.bindInt, "sqlite3_bind_int64");
    take(api.bindDouble, "sqlite3_bind_double");    take(api.bindText, "sqlite3_bind_text");
    take(api.columnCount, "sqlite3_column_count");  take(api.columnName, "sqlite3_column_name");
    take(api.columnType, "sqlite3_column_type");    take(api.columnInt, "sqlite3_column_int64");
    take(api.columnDouble, "sqlite3_column_double"); take(api.columnText, "sqlite3_column_text");
    take(api.columnBlob, "sqlite3_column_blob");    take(api.columnBytes, "sqlite3_column_bytes");
    if (all) state = 1;
    return state > 0 ? &api : nullptr;
}

map<long long, void*> sqliteOpen;           // القواعد المفتوحة برقم لكل منها

Value sqliteCall(const string& name, const vector<Value>& a) {
    const SqliteApi* api = sqliteApi();
    if (name == "_sqlite_available") return Value::Bool(api != nullptr);
    if (!api) throw runtime_error("SQLite is not available on this system (Windows 10 or newer is needed)");
    if (name == "_sqlite_open") {
        if (a[0].type != Value::TEXT || a[0].text.empty()) throw runtime_error("SQL: a database needs a file name");
        ifstream existing(filesystem::u8path(a[0].text), ios::binary);    // ملف JSON من مكتبة sqlite القديمة
        if (existing.get() == '{') return Value(0LL);
        existing.close();
        void* db = nullptr;
        if (api->open(a[0].text.c_str(), &db) != 0) {
            string why = db ? api->errmsg(db) : "cannot open the database";
            api->close(db);
            throw runtime_error("SQL: " + why);
        }
        static long long last = 0;
        sqliteOpen[++last] = db;
        return Value(last);
    }
    auto found = sqliteOpen.find(a[0].asNumber());
    if (found == sqliteOpen.end()) throw runtime_error("SQL: the database is closed");
    void* db = found->second;
    auto fail = [&]() -> void { throw runtime_error(string("SQL: ") + api->errmsg(db)); };
    if (name == "_sqlite_close") {
        api->close(db);
        sqliteOpen.erase(found);
        return Value();
    }
    if (a[1].type != Value::TEXT) throw runtime_error("SQL: the query must be a text");
    if (name == "_sqlite_script") {             // عدة أوامر دفعة واحدة
        if (api->exec(db, a[1].text.c_str(), nullptr, nullptr, nullptr) != 0) fail();
        return Value();
    }
    void* statement = nullptr;
    const char* rest = nullptr;
    if (api->prepare(db, a[1].text.c_str(), -1, &statement, &rest) != 0) fail();
    struct Guard { const SqliteApi* api; void* s; ~Guard() { if (s) api->finalize(s); } } guard{api, statement};
    while (rest && (*rest == ';' || isspace((unsigned char)*rest))) rest++;
    if (rest && *rest) throw runtime_error("SQL: only one statement at a time (use executescript)");
    vector<Value> names, rows;
    if (statement) {
        const Value& given = a[2];
        int wanted = api->paramCount(statement);
        auto bind = [&](int at, const Value& v) {
            int r;
            if (v.isWhole()) r = api->bindInt(statement, at, v.number);
            else if (v.type == Value::REAL) r = api->bindDouble(statement, at, v.real);
            else if (v.type == Value::NONE) r = api->bindNull(statement, at);
            else if (v.type == Value::TEXT)        // -1 = SQLITE_TRANSIENT
                r = api->bindText(statement, at, v.text.data(), (int)v.text.size(), (void (*)(void*))-1);
            else throw runtime_error("SQL: a parameter must be a number or a text");
            if (r != 0) fail();
        };
        if (given.type == Value::DICT) {          // :name
            for (int k = 1; k <= wanted; k++) {
                const char* label = api->paramName(statement, k);
                if (!label) throw runtime_error("SQL: a dictionary needs :name parameters");
                size_t n = 0;
                for (; n < given.keys->size(); n++)
                    if ((*given.keys)[n].show() == label + 1) break;
                if (n == given.keys->size()) throw runtime_error(string("SQL: missing parameter ") + label);
                bind(k, (*given.items)[n]);
            }
        } else {
            if (given.type != Value::LIST) throw runtime_error("SQL: parameters must be a list or a tuple");
            if ((int)given.items->size() != wanted) throw runtime_error("SQL: wrong number of parameters");
            for (int k = 0; k < wanted; k++) bind(k + 1, (*given.items)[k]);
        }
        int columns = api->columnCount(statement);
        for (int k = 0; k < columns; k++) names.push_back(Value(string(api->columnName(statement, k))));
        while (true) {
            int r = api->step(statement);
            if (r == 101) break;                  // SQLITE_DONE
            if (r != 100) fail();                 // SQLITE_ROW
            vector<Value> row;
            for (int k = 0; k < columns; k++) {
                int type = api->columnType(statement, k);
                if (type == 1) row.push_back(Value(api->columnInt(statement, k)));
                else if (type == 2) row.push_back(Value::Real(api->columnDouble(statement, k)));
                else if (type == 5) row.push_back(Value(string()));   // NULL
                else {
                    const char* p = type == 4 ? (const char*)api->columnBlob(statement, k)
                                              : (const char*)api->columnText(statement, k);
                    int size = api->columnBytes(statement, k);
                    row.push_back(Value(p ? string(p, size) : string()));
                }
            }
            Value r2 = Value::List(row);
            r2.frozen = true;
            rows.push_back(r2);
            if (rows.size() > 100000) throw runtime_error("SQL: too many rows (use LIMIT)");
        }
    }
    return Value::List({Value::List(names), Value::List(rows), Value((long long)api->changes(db)),
                        Value(api->lastId(db)), Value::Bool(!api->autocommit(db))});
}
