// جزء من مفسر Pristern، يُضمّن من pristern.cpp
// ---------- جسر Python: مكتبات Python الحقيقية (from python import numpy as np) ----------
// يشغل Python المثبتة على الجهاز كعملية ثانية، ويتبادل معها أسطر JSON

const char* pythonHelper = R"PY(
import sys, os, json, math, operator, importlib
_in = os.fdopen(os.dup(0), 'r', encoding='utf-8', newline='\n')
_out = os.fdopen(os.dup(1), 'w', encoding='utf-8', newline='\n')
os.dup2(2, 1)
sys.stdin = open(os.devnull)
objects, numbers, callbacks, last = {}, {}, {}, [0]

def send(m):
    _out.write(json.dumps(m, ensure_ascii=False).encode('utf-8', 'replace').decode('utf-8') + '\n')
    _out.flush()

class Out:
    encoding = 'utf-8'
    def write(self, s):
        if s: send({'out': str(s)})
        return len(s)
    def flush(self): pass
    def isatty(self): return False
sys.stdout = Out()

def ref(v):
    k = numbers.get(id(v))
    if k is None:
        last[0] += 1
        k = numbers[id(v)] = last[0]
        objects[k] = v
    return {'r': k}

def enc(v, depth=0):
    t = type(v)
    if v is None or t is bool: return v
    if t is int and -9 * 10**18 <= v <= 9 * 10**18: return v
    if t is float and math.isfinite(v): return v
    if t is str and len(v) <= 1000000: return v
    if t.__module__ == 'numpy' and getattr(v, 'ndim', None) == 0 and hasattr(v, 'item'):
        x = v.item()
        if type(x) in (bool, int, float, str): return enc(x)
    if depth < 6 and t in (list, tuple) and len(v) <= 100000:
        return {'l' if t is list else 't': [enc(x, depth + 1) for x in v]}
    if depth < 6 and t is dict and len(v) <= 100000 and all(type(k) in (str, int) for k in v):
        return {'d': [[k, enc(x, depth + 1)] for k, x in v.items()]}
    return ref(v)

def dec(x):
    if not isinstance(x, dict): return x
    if 'r' in x: return objects[x['r']]
    if 'l' in x: return [dec(v) for v in x['l']]
    if 't' in x: return tuple(dec(v) for v in x['t'])
    if 'd' in x: return {dec(k): dec(v) for k, v in x['d']}
    if 's' in x: return slice(*[dec(v) for v in x['s']])
    k = x['f']
    if k not in callbacks:
        def callback(*args, _k=k):
            send({'call': _k, 'args': [enc(a) for a in args]})
            return serve()
        callbacks[k] = callback
    return callbacks[k]

def load(name, names):
    module = importlib.import_module(name)
    if not names: return module
    out = []
    for n in names:
        if not hasattr(module, n): importlib.import_module(name + '.' + n)
        out.append(getattr(module, n))
    return out

binary = {'+': operator.add, '-': operator.sub, '*': operator.mul, '/': operator.truediv,
          '//': operator.floordiv, '%': operator.mod, '**': operator.pow,
          '==': operator.eq, '!=': operator.ne, '<': operator.lt, '>': operator.gt,
          '<=': operator.le, '>=': operator.ge}

def handle(m):
    op = m['op']
    if op == 'import':
        got = load(m['n'], m.get('names'))
        return {'l': [ref(x) for x in got]} if m.get('names') else ref(got)
    a = [dec(v) for v in m.get('a', [])]
    k = {n: dec(v) for n, v in m.get('k', [])}
    o = a.pop(0)
    if op == 'call': return enc(o(*a, **k))
    if op == 'method': return enc(getattr(o, m['n'])(*a, **k))
    if op == 'get': return enc(getattr(o, m['n']))
    if op == 'set': return setattr(o, m['n'], a[0])
    if op == 'item': return enc(o[a[0]])
    if op == 'setitem':
        o[a[0]] = a[1]
        return None
    if op == 'binary': return enc(binary[m['n']](o, a[0]))
    if op == 'str': return str(o)
    if op == 'repr': return repr(o)
    if op == 'truth': return bool(o)
    if op == 'len': return len(o)
    if op == 'contains': return a[0] in o
    if op == 'number': return enc({'int': int, 'float': float, 'abs': abs}[m['n']](o))
    if op == 'iter':
        out = []
        for x in o:
            if len(out) >= 100000: raise ValueError('too many items')
            out.append(enc(x))
        return {'l': out}
    raise ValueError('unknown request ' + op)

def serve():
    while True:
        line = _in.readline()
        if not line: os._exit(0)
        m = json.loads(line)
        if 'ret' in m: return dec(m['ret'])
        if 'err' in m: raise RuntimeError(m['err'])
        try:
            for k in m.get('free', []):
                v = objects.pop(k, None)
                if v is not None: numbers.pop(id(v), None)
            send({'ret': handle(m)})
        except SystemExit as e:
            send({'exit': e.code if isinstance(e.code, int) else (0 if e.code is None else 1)})
        except BaseException as e:
            send({'e': type(e).__name__ + ': ' + str(e)})

send({'ready': 1})
serve()
)PY";

vector<long long>& pythonFreed() { static vector<long long>* freed = new vector<long long>(); return *freed; }
PyRef::~PyRef() { pythonFreed().push_back(id); }

FILE* toPython = nullptr;
FILE* fromPython = nullptr;
vector<Value> pythonCallbacks;

#ifdef _WIN32
// يشغل برنامجًا دون صدفة، مع اقتباس القيم التي فيها فراغ
intptr_t spawnProgram(int mode, const vector<wstring>& args) {
    vector<wstring> quoted;
    for (const wstring& a : args)
        quoted.push_back(a.find_first_of(L" \t\"") == wstring::npos ? a : L"\"" + a + L"\"");
    vector<const wchar_t*> list;
    for (const wstring& a : quoted) list.push_back(a.c_str());
    list.push_back(nullptr);
    return _wspawnvp(mode, args[0].c_str(), list.data());
}
#endif

vector<string> pythonNames() {
    if (const char* chosen = getenv("PRISTERN_PYTHON")) return {chosen};
#ifdef _WIN32
    return {"python", "py"};
#else
    return {"python3", "python"};
#endif
}

bool startPython(const string& program, const filesystem::path& script) {
    int down[2], up[2];
    cout << flush;
#ifdef _WIN32
    if (_pipe(down, 65536, _O_BINARY | _O_NOINHERIT)) return false;
    if (_pipe(up, 65536, _O_BINARY | _O_NOINHERIT)) { _close(down[0]); _close(down[1]); return false; }
    int in = _dup(0), out = _dup(1);
    _dup2(down[0], 0);
    _dup2(up[1], 1);
    intptr_t child = spawnProgram(_P_NOWAIT, {filesystem::u8path(program).wstring(), L"-u", script.wstring()});
    if (in >= 0) { _dup2(in, 0); _close(in); }
    if (out >= 0) { _dup2(out, 1); _close(out); }
    _close(down[0]);
    _close(up[1]);
    FILE* to = _fdopen(down[1], "wb");
    FILE* from = _fdopen(up[0], "rb");
    bool started = child != -1;
#else
    if (pipe(down)) return false;
    if (pipe(up)) { close(down[0]); close(down[1]); return false; }
    signal(SIGPIPE, SIG_IGN);
    pid_t child = fork();
    if (child == 0) {
        dup2(down[0], 0);
        dup2(up[1], 1);
        close(down[0]); close(down[1]); close(up[0]); close(up[1]);
        string file = script.string();
        execlp(program.c_str(), program.c_str(), "-u", file.c_str(), (char*)nullptr);
        _exit(127);
    }
    close(down[0]);
    close(up[1]);
    FILE* to = fdopen(down[1], "wb");
    FILE* from = fdopen(up[0], "rb");
    bool started = child > 0;
#endif
    toPython = to;
    fromPython = from;
    string line;
    int c = EOF;
    if (started)
        while ((c = fgetc(fromPython)) != EOF && c != '\n') line += (char)c;
    if (c == '\n' && line.find("ready") != string::npos) return true;
    fclose(toPython);
    fclose(fromPython);
    toPython = fromPython = nullptr;
    return false;
}

void needPython() {
    if (toPython) return;
    random_device source;
    filesystem::path script = filesystem::temp_directory_path() /
        ("pristern_py_" + to_string(source()) + to_string(source()) + ".py");
    {
        ofstream file(script, ios::binary);
        file << pythonHelper;
        if (!file) throw runtime_error("cannot write a temporary file for Python");
    }
    bool ok = false;
    for (const string& program : pythonNames())
        if ((ok = startPython(program, script))) break;
    error_code ignored;
    filesystem::remove(script, ignored);        // قرأتها Python قبل أن تعلن جاهزيتها
    if (!ok) throw runtime_error("Python is not installed: install it from python.org and choose Add to PATH");
}

string pyEncode(const Value& v, int depth = 0) {
    if (v.py) return "{\"r\":" + to_string(v.py->id) + "}";
    if (depth > 40) throw runtime_error("data too deeply nested");
    if (isFunction(v)) {
        size_t k = 0;
        while (k < pythonCallbacks.size() && !equals(pythonCallbacks[k], v)) k++;
        if (k == pythonCallbacks.size()) pythonCallbacks.push_back(v);
        return "{\"f\":" + to_string(k) + "}";
    }
    if (v.type == Value::LIST) {
        string r = v.frozen ? "{\"t\":[" : "{\"l\":[";
        for (size_t k = 0; k < v.items->size(); k++) r += (k ? "," : "") + pyEncode((*v.items)[k], depth + 1);
        return r + "]}";
    }
    if (v.type == Value::DICT) {
        string r = "{\"d\":[";
        for (size_t k = 0; k < v.keys->size(); k++)
            r += string(k ? "," : "") + "[" + pyEncode((*v.keys)[k], depth + 1) + "," + pyEncode((*v.items)[k], depth + 1) + "]";
        return r + "]}";
    }
    if (v.type == Value::OBJECT) throw runtime_error("this value cannot be given to Python");
    return toJson(v);
}

Value pyDecode(const Value& v) {
    if (v.type != Value::DICT) return v;
    const string& tag = (*v.keys)[0].text;
    const Value& body = (*v.items)[0];
    if (tag == "r") {
        Value r;
        r.type = Value::OBJECT;
        r.text = "@py";
        r.py = make_shared<PyRef>(body.number);
        r.number = body.number;
        return r;
    }
    if (tag == "d") {
        Value d = Value::Dict();
        for (const Value& pair : *body.items) entry(d, pyDecode((*pair.items)[0]), true) = pyDecode((*pair.items)[1]);
        return d;
    }
    vector<Value> out;
    for (const Value& x : *body.items) out.push_back(pyDecode(x));
    Value r = Value::List(out);
    r.frozen = tag == "t";
    return r;
}

void pyWrite(const string& line) {
    if (fwrite(line.data(), 1, line.size(), toPython) != line.size() || fputc('\n', toPython) == EOF || fflush(toPython))
        throw runtime_error("Python stopped");
}

// يرسل طلبًا وينتظر الجواب، وينفذ دوال Pristern التي تستدعيها Python أثناء ذلك
Value pyRequest(string body) {
    needPython();
    if (!pythonFreed().empty()) {
        string list;
        for (long long id : pythonFreed()) list += (list.empty() ? "" : ",") + to_string(id);
        pythonFreed().clear();
        body = "{\"free\":[" + list + "]," + body.substr(1);
    }
    pyWrite(body);
    while (true) {
        string line;
        int c;
        while ((c = fgetc(fromPython)) != EOF && c != '\n') {
            line += (char)c;
            if (line.size() > 20000000) throw runtime_error("text too large");
        }
        if (c == EOF) throw runtime_error("Python stopped");
        Value m = fromJson(line);
        const string key = (*m.keys)[0].text;
        const Value value = (*m.items)[0];
        if (key == "ret") return pyDecode(value);
        if (key == "e") throw runtime_error("Python: " + value.text);
        if (key == "out") { cout << value.text << flush; continue; }
        if (key == "exit") { cout << flush; exit((int)value.number); }
        // call: دالة Pristern تستدعيها Python (مثل ضغط زر)
        try {
            Value f = pythonCallbacks.at((size_t)value.number);
            vector<Value> args;
            for (const Value& x : *(*m.items)[1].items) args.push_back(pyDecode(x));
            if (f.fn && args.size() > f.fn->params.size()) args.resize(f.fn->params.size());
            Value result = ::apply(f, args);
            pyWrite("{\"ret\":" + pyEncode(result) + "}");
        } catch (const exception& e) {
            pyWrite("{\"err\":" + toJson(Value(string(e.what()))) + "}");
        }
    }
}

// طلب على كائن: {"op":..,"n":..,"a":[الكائن، القيم],"k":[[الاسم، القيمة]]}
Value pyOn(const string& op, const string& name, const vector<Value>& values, const Named& named = Named()) {
    string body = "{\"op\":\"" + op + "\",\"n\":" + toJson(Value(name)) + ",\"a\":[";
    for (size_t k = 0; k < values.size(); k++) body += (k ? "," : "") + pyEncode(values[k]);
    body += "],\"k\":[";
    bool first = true;
    for (const auto& n : named) {
        body += string(first ? "" : ",") + "[" + toJson(Value(n.first)) + "," + pyEncode(n.second) + "]";
        first = false;
    }
    return pyRequest(body + "]}");
}

string pyShow(const Value& v, bool quoted) { return pyOn(quoted ? "repr" : "str", "", {v}).text; }
bool pyTruth(const Value& v) { return pyOn("truth", "", {v}).truth(); }
Value pyOperator(const string& op, const Value& x, const Value& y) {
    // الطرف الأيسر يرسل أولًا، وPython تختار __add__ أو __radd__
    return pyOn("binary", op, {x, y});
}
Value pyAttribute(const Value& object, const string& name) { return pyOn("get", name, {object}); }
void pySetAttribute(const Value& object, const string& name, const Value& v) { pyOn("set", name, {object, v}); }
Value pyItem(const Value& object, const Value& index) { return pyOn("item", "", {object, index}); }
void pySetItem(const Value& object, const Value& index, const Value& v) { pyOn("setitem", "", {object, index, v}); }
Value pyMethod(const Value& object, const string& name, const vector<Value>& args, const Named& named) {
    vector<Value> all = {object};
    all.insert(all.end(), args.begin(), args.end());
    return pyOn("method", name, all, named);
}
Value pyCall(const Value& object, const vector<Value>& args, const Named& named) {
    vector<Value> all = {object};
    all.insert(all.end(), args.begin(), args.end());
    return pyOn("call", "", all, named);
}
Value pySlice(const Value& object, const Value& from, const Value& to, const Value& step) {
    Value part = pyRequest("{\"op\":\"item\",\"a\":[" + pyEncode(object) + ",{\"s\":[" + pyEncode(from) + "," +
                           pyEncode(to) + "," + pyEncode(step) + "]}]}");
    return part;
}
bool pyContains(const Value& object, const Value& item) { return pyOn("contains", "", {object, item}).truth(); }
Value pyNumber(const string& kind, const Value& object) { return pyOn("number", kind, {object}); }
Value pyLength(const Value& object) { return pyOn("len", "", {object}); }
vector<Value> pyItems(const Value& object) { return *pyOn("iter", "", {object}).items; }

// spec: "الوحدة" أو "الوحدة:اسم1,اسم2"  و  aliases أسماء المتغيرات
void pyImport(const string& module, const vector<string>& names, const vector<string>& aliases) {
    string list;
    for (const string& n : names) list += (list.empty() ? "" : ",") + toJson(Value(n));
    Value got = pyRequest("{\"op\":\"import\",\"n\":" + toJson(Value(module)) + ",\"names\":[" + list + "]}");
    if (names.empty()) scopes[0][aliases[0]] = got;
    else
        for (size_t k = 0; k < names.size(); k++) scopes[0][aliases[k]] = (*got.items)[k];
}

// pristern pip install numpy
int pipCommand(int argc, char* argv[]) {
    for (const string& program : pythonNames()) {
#ifdef _WIN32
        vector<wstring> args = {filesystem::u8path(program).wstring(), L"-m", L"pip"};
        for (int k = 2; k < argc; k++) args.push_back(filesystem::path(argv[k]).wstring());
        intptr_t code = spawnProgram(_P_WAIT, args);
        if (code != -1) return (int)code;
#else
        vector<char*> args = {(char*)program.c_str(), (char*)"-m", (char*)"pip"};
        for (int k = 2; k < argc; k++) args.push_back(argv[k]);
        args.push_back(nullptr);
        pid_t child = fork();
        if (child == 0) { execvp(args[0], args.data()); _exit(127); }
        int status = 0;
        waitpid(child, &status, 0);
        if (WIFEXITED(status) && WEXITSTATUS(status) != 127) return WEXITSTATUS(status);
#endif
    }
    cout << "Python is not installed: install it from python.org" << endl;
    return 1;
}
