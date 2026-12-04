//////////////////////////////////////////////////////////////////////
// Far Cry 1.4 engine string layout.
//
// The retail engine DLLs were built with STLport 4.6, where std::string is
// three pointers: start, finish, end of storage (12 bytes). CryGame built
// with a modern Visual C++ has a different std::string (24 bytes, short
// strings stored inline). A string that crosses into the engine, or that
// lives in a struct the engine filled in, must be converted.
//
// Only read-only uses are converted: the engine copies what it is given and
// never frees it, and CryGame only reads strings that belong to the engine.
//////////////////////////////////////////////////////////////////////
#ifndef ENGINE_STL_H
#define ENGINE_STL_H

#include <string.h>

#ifdef FC_MODERN_MSVC

// A string the engine can read, pointing at text that must outlive the call.
struct SEngineString
{
	const char *m_pStart;
	const char *m_pFinish;
	const char *m_pEnd;

	SEngineString() { Set(""); }
	explicit SEngineString(const char *s) { Set(s); }
	void Set(const char *s)
	{
		if (!s)
			s = "";
		m_pStart = s;
		m_pFinish = s + strlen(s);
		m_pEnd = m_pFinish + 1;
	}
	const string &Ref() const { return *reinterpret_cast<const string *>(this); }
	string &Ref() { return *reinterpret_cast<string *>(this); }
};

// Text of a std::string that the engine owns (its first member is the text).
inline const char *EngineStringCStr(const string &s)
{
	const char *p = *reinterpret_cast<const char * const *>(&s);
	return p ? p : "";
}

// Copy of a std::string that the engine owns (it may hold binary data).
inline string EngineStringCopy(const string &s)
{
	const char * const *p = reinterpret_cast<const char * const *>(&s);
	return (p[0] && p[1] > p[0]) ? string(p[0], p[1] - p[0]) : string();
}

#define ENGINE_STRING_ARG(str_var, text)   SEngineString str_var(text)
#define ENGINE_STRING_REF(str_var)         (str_var).Ref()

#else

inline const char *EngineStringCStr(const string &s) { return s.c_str(); }
inline string EngineStringCopy(const string &s) { return s; }
#define ENGINE_STRING_ARG(str_var, text)   string str_var(text)
#define ENGINE_STRING_REF(str_var)         (str_var)

#endif // FC_MODERN_MSVC

#endif // ENGINE_STL_H
