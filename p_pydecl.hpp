// جزء من مفسر Pristern، يُضمّن من pristern.cpp
// تعريفات جسر Python التي يحتاجها المنفذ (جسمها في p_python.hpp)
bool pyContains(const Value&, const Value&);
Value pyAttribute(const Value&, const string&);
void pySetAttribute(const Value&, const string&, const Value&);
Value pyItem(const Value&, const Value&);
void pySetItem(const Value&, const Value&, const Value&);
Value pyMethod(const Value&, const string&, const vector<Value>&, const Named&);
Value pyCall(const Value&, const vector<Value>&, const Named&);
Value pySlice(const Value&, const Value&, const Value&, const Value&);
Value pyNumber(const string&, const Value&);
Value pyLength(const Value&);
vector<Value> pyItems(const Value&);
void pyImport(const string&, const vector<string>&, const vector<string>&);
