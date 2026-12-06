#include "AutoEqSearch.h"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <cctype>

namespace autoeq {

const wchar_t* const kHost = L"raw.githubusercontent.com";
const wchar_t* const kIndexPath = L"/jaakkopasanen/AutoEq/master/results/INDEX.md";

bool IsSafePath(const std::string& path)
{
    if (path.empty() || path.size() > 300 || path.front() == '/' || path.back() == '/')
        return false;
    if (path.find("..") != std::string::npos || path.find("//") != std::string::npos || path.find('/') == std::string::npos)
        return false;
    for (char c : path)
    {
        const unsigned char u = static_cast<unsigned char>(c);
        const bool ok = std::isalnum(u) || c == '%' || c == '.' || c == '_' || c == '-' || c == '(' || c == ')' || c == '/' || c == '~' || c == '+' || c == '\'' || c == ',' || c == '&' || c == '!';
        if (!ok)
            return false;
    }
    return true;
}

std::vector<Entry> ParseIndex(const std::string& md)
{
    std::vector<Entry> out;
    size_t pos = 0;
    while (pos < md.size())
    {
        size_t eol = md.find('\n', pos);
        if (eol == std::string::npos)
            eol = md.size();
        std::string line = md.substr(pos, eol - pos);
        pos = eol + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        if (line.compare(0, 3, "- [") != 0)
            continue;
        const size_t a = line.find("](./");
        if (a == std::string::npos || a < 4)
            continue;
        const size_t b = line.find(") by ", a + 4);     // der Pfad darf selbst Klammern enthalten, z. B. "(ANC%20Off)"; das Ende ist immer ") by "
        if (b == std::string::npos)
            continue;
        Entry e;
        e.name = line.substr(3, a - 3);
        e.path = line.substr(a + 4, b - (a + 4));
        std::string rest = line.substr(b + 5);
        const size_t on = rest.find(" on ");
        e.source = on == std::string::npos ? rest : rest.substr(0, on);
        if (e.name.empty() || e.name.size() > 120 || !IsSafePath(e.path))
            continue;
        out.push_back(std::move(e));
    }
    return out;
}

static std::string Lower(std::string s)
{
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<int> Search(const std::vector<Entry>& list, const std::string& query, size_t maxResults)
{
    std::vector<std::string> words;
    {
        std::string w;
        for (char c : Lower(query))
        {
            if (c == ' ' || c == '\t')
            {
                if (!w.empty()) words.push_back(w);
                w.clear();
            }
            else
                w += c;
        }
        if (!w.empty()) words.push_back(w);
    }
    std::vector<int> res;
    if (words.empty())
        return res;
    struct Hit { int idx, score, srcRank; };
    std::vector<Hit> hits;
    const std::string whole = Lower(query);
    for (size_t i = 0; i < list.size(); ++i)
    {
        const std::string name = Lower(list[i].name), src = Lower(list[i].source), hay = name + " " + src;
        bool all = true;
        for (const std::string& w : words)
            if (hay.find(w) == std::string::npos) { all = false; break; }
        if (!all)
            continue;
        int score = 2;
        if (name.compare(0, whole.size(), whole) == 0) score = 0;
        else if (name.find(whole) != std::string::npos) score = 1;
        const int rank = src == "oratory1990" ? 0 : (src == "crinacle" ? 1 : 2);
        hits.push_back({ static_cast<int>(i), score, rank });
    }
    std::stable_sort(hits.begin(), hits.end(), [](const Hit& x, const Hit& y) { return x.score != y.score ? x.score < y.score : x.srcRank < y.srcRank; });
    for (const Hit& h : hits)
    {
        if (res.size() >= maxResults)
            break;
        res.push_back(h.idx);
    }
    return res;
}

std::wstring ParametricUrlPath(const Entry& e)
{
    const size_t slash = e.path.rfind('/');
    const std::string last = slash == std::string::npos ? e.path : e.path.substr(slash + 1);
    const std::string full = "/jaakkopasanen/AutoEq/master/results/" + e.path + "/" + last + "%20ParametricEQ.txt";
    return std::wstring(full.begin(), full.end());          // nur ASCII (IsSafePath)
}

bool HttpGet(const std::wstring& path, std::string& out, size_t maxBytes)
{
    out.clear();
    HINTERNET ses = WinHttpOpen(L"DuncansEqualizer/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses)
        return false;
    WinHttpSetTimeouts(ses, 8000, 8000, 15000, 30000);
    bool ok = false;
    if (HINTERNET con = WinHttpConnect(ses, kHost, INTERNET_DEFAULT_HTTPS_PORT, 0))
    {
        if (HINTERNET req = WinHttpOpenRequest(con, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE))
        {
            if (WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr))
            {
                DWORD status = 0, sz = sizeof(status);
                WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
                if (status == 200)
                {
                    ok = true;
                    char buf[16384];
                    DWORD got = 0;
                    while (WinHttpReadData(req, buf, sizeof(buf), &got) && got)
                    {
                        if (out.size() + got > maxBytes) { ok = false; break; }
                        out.append(buf, got);
                    }
                }
            }
            WinHttpCloseHandle(req);
        }
        WinHttpCloseHandle(con);
    }
    WinHttpCloseHandle(ses);
    if (!ok)
        out.clear();
    return ok;
}

}  // namespace autoeq
