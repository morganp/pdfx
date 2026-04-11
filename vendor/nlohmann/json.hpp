// STUB HEADER -- replace with the real single-header nlohmann/json release.
//
// Download the real header from:
//   https://github.com/nlohmann/json/releases/latest
//   (single-file: include/nlohmann/json.hpp, or the amalgamated json.hpp)
//
// This stub provides just enough declarations for IDE type-checking.
// It will NOT compile a working binary -- you must replace it.

#ifndef NLOHMANN_JSON_HPP
#define NLOHMANN_JSON_HPP

#include <string>
#include <vector>
#include <map>
#include <stdexcept>
#include <iosfwd>

namespace nlohmann {

class json {
public:
    using iterator       = std::map<std::string, json>::iterator;
    using const_iterator = std::map<std::string, json>::const_iterator;

    // Construction
    json() = default;
    json(std::nullptr_t) {}
    json(bool v) : m_bool(v), m_type(T_BOOL) {}
    json(int v) : m_int(static_cast<long long>(v)), m_type(T_INT) {}
    json(long long v) : m_int(v), m_type(T_INT) {}
    json(double v) : m_double(v), m_type(T_DOUBLE) {}
    json(const std::string& v) : m_string(v), m_type(T_STRING) {}
    json(const char* v) : m_string(v), m_type(T_STRING) {}

    // Parsing
    static json parse(const std::string& s);
    static json parse(std::istream& s);
    friend std::istream& operator>>(std::istream& is, json& j);

    // Access
    json& operator[](const std::string& key);
    const json& operator[](const std::string& key) const;
    json& operator[](size_t idx);
    const json& operator[](size_t idx) const;
    json& at(const std::string& key);
    const json& at(const std::string& key) const;

    template<typename T> T get() const { return T{}; }
    template<typename T> T value(const std::string&, T def) const { return def; }

    bool contains(const std::string& key) const { return false; }
    bool is_null() const { return m_type == T_NULL; }
    bool is_object() const { return m_type == T_OBJECT; }
    bool is_array() const { return m_type == T_ARRAY; }
    bool is_string() const { return m_type == T_STRING; }
    bool is_number() const { return m_type == T_INT || m_type == T_DOUBLE; }
    bool is_boolean() const { return m_type == T_BOOL; }

    iterator begin();
    iterator end();
    const_iterator begin() const;
    const_iterator end() const;
    size_t size() const { return 0; }
    bool empty() const { return true; }

    struct exception : std::runtime_error {
        using std::runtime_error::runtime_error;
        int id = 0;
    };
    struct parse_error : exception { using exception::exception; };
    struct out_of_range : exception { using exception::exception; };
    struct type_error : exception { using exception::exception; };

private:
    enum Type { T_NULL, T_BOOL, T_INT, T_DOUBLE, T_STRING, T_ARRAY, T_OBJECT };
    Type m_type = T_NULL;
    bool m_bool = false;
    long long m_int = 0;
    double m_double = 0.0;
    std::string m_string;
    std::map<std::string, json> m_object;
    std::vector<json> m_array;
};

// Template specialisations that PDFXContainer.cpp uses
template<> inline std::string json::get<std::string>() const { return m_string; }
template<> inline double      json::get<double>()      const { return m_double; }
template<> inline float       json::get<float>()       const { return static_cast<float>(m_double); }
template<> inline int         json::get<int>()         const { return static_cast<int>(m_int); }
template<> inline bool        json::get<bool>()        const { return m_bool; }

template<> inline std::string json::value<std::string>(const std::string&, std::string def) const { return m_string.empty() ? def : m_string; }
template<> inline float       json::value<float>(const std::string&, float def) const { return m_double == 0.0 ? def : static_cast<float>(m_double); }
template<> inline double      json::value<double>(const std::string&, double def) const { return m_double == 0.0 ? def : m_double; }

} // namespace nlohmann

#endif // NLOHMANN_JSON_HPP
