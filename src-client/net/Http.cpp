#include "net/Http.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <string>

namespace levi_tiktok::net {
namespace {
std::wstring widen(std::string const& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring out((size_t)(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n);
    return out;
}
struct H { HINTERNET h{}; explicit H(HINTERNET v=nullptr):h(v){} ~H(){if(h)WinHttpCloseHandle(h);} H(H const&)=delete; };
}
HttpResult httpGet(std::string const& url, std::string const& headers) {
    HttpResult out;
    auto wurl=widen(url);
    URL_COMPONENTS u{}; u.dwStructSize=sizeof(u); u.dwSchemeLength=(DWORD)-1; u.dwHostNameLength=(DWORD)-1; u.dwUrlPathLength=(DWORD)-1; u.dwExtraInfoLength=(DWORD)-1;
    if(!WinHttpCrackUrl(wurl.c_str(),(DWORD)wurl.size(),0,&u)){out.error="Invalid URL";return out;}
    std::wstring host(u.lpszHostName,u.dwHostNameLength), path(u.lpszUrlPath,u.dwUrlPathLength);
    path.append(u.lpszExtraInfo,u.dwExtraInfoLength);
    H session(WinHttpOpen(L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/131.0.0.0 Safari/537.36",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
    if(!session.h){out.error="WinHttpOpen failed";return out;}
    WinHttpSetTimeouts(session.h,10000,10000,15000,15000);
    H conn(WinHttpConnect(session.h,host.c_str(),u.nPort,0));
    if(!conn.h){out.error="WinHttpConnect failed";return out;}
    H req(WinHttpOpenRequest(conn.h,L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,u.nScheme==INTERNET_SCHEME_HTTPS?WINHTTP_FLAG_SECURE:0));
    if(!req.h){out.error="WinHttpOpenRequest failed";return out;}
    auto wh=widen(headers);
    if(!WinHttpSendRequest(req.h,wh.empty()?WINHTTP_NO_ADDITIONAL_HEADERS:wh.c_str(),wh.empty()?0:(DWORD)-1,WINHTTP_NO_REQUEST_DATA,0,0,0)||!WinHttpReceiveResponse(req.h,nullptr)){out.error="HTTP request failed: "+std::to_string(GetLastError());return out;}
    DWORD status=0,sz=sizeof(status); WinHttpQueryHeaders(req.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&sz,WINHTTP_NO_HEADER_INDEX); out.status=(int)status;
    char buf[16384]; DWORD got=0;
    do { got=0; if(!WinHttpReadData(req.h,buf,sizeof(buf),&got)){out.error="HTTP read failed";return out;} if(got)out.body.append(buf,got); if(out.body.size()>8*1024*1024){out.error="HTTP response too large";return out;} } while(got);
    return out;
}
}
