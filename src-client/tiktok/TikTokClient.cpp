#include "tiktok/TikTokClient.h"
#include "net/Http.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <zlib.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <regex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace levi_tiktok {
namespace {
using Bytes = std::vector<unsigned char>;
std::wstring widen(std::string const& s) {
    int n=MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0);
    std::wstring w((size_t)(n>0?n:0),L'\0'); if(n>0)MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),w.data(),n); return w;
}
void varint(Bytes& b,uint64_t v){while(v>127){b.push_back((unsigned char)((v&127)|128));v>>=7;}b.push_back((unsigned char)v);}
void vfield(Bytes& b,int n,uint64_t v){varint(b,((uint64_t)n<<3)|0);varint(b,v);}
void bfield(Bytes& b,int n,Bytes const& v){varint(b,((uint64_t)n<<3)|2);varint(b,v.size());b.insert(b.end(),v.begin(),v.end());}
void sfield(Bytes& b,int n,std::string const& s){bfield(b,n,Bytes(s.begin(),s.end()));}
struct Field { uint64_t number=0; uint64_t scalar=0; Bytes bytes; bool isBytes=false; };
std::vector<Field> decode(Bytes const& b) {
    std::vector<Field> out; size_t p=0;
    auto read=[&](){uint64_t v=0;int shift=0;while(p<b.size()&&shift<64){auto c=b[p++];v|=(uint64_t)(c&127)<<shift;if(!(c&128))return v;shift+=7;}return uint64_t(0);};
    while(p<b.size()){uint64_t tag=read();if(!tag)break;int wt=(int)(tag&7);Field f;f.number=tag>>3;
        if(wt==0)f.scalar=read();
        else if(wt==2){uint64_t n=read();if(n>b.size()-p)break;f.bytes.assign(b.begin()+p,b.begin()+p+(size_t)n);p+=(size_t)n;f.isBytes=true;}
        else if(wt==1){if(p+8>b.size())break;p+=8;} else if(wt==5){if(p+4>b.size())break;p+=4;} else break;
        out.push_back(std::move(f));
    } return out;
}
std::string bytesText(std::vector<Field> const& fs,int field) {
    for(auto const& f:fs) if((int)f.number==field&&f.isBytes) return std::string(f.bytes.begin(),f.bytes.end());
    return {};
}
uint64_t varValue(std::vector<Field> const& fs,int field) {
    for(auto const& f:fs) if((int)f.number==field&&!f.isBytes) return f.scalar;
    return 0;
}
Bytes outer(std::string const& type,Bytes const& payload,uint64_t logId=0) {
    Bytes b; sfield(b,6,"pb");sfield(b,7,type);if(logId)vfield(b,2,logId);bfield(b,8,payload);return b;
}
Bytes heartbeat(std::string const& room){Bytes p;vfield(p,1,std::stoull(room));return outer("hb",p);}
Bytes enterRoom(std::string const& room){Bytes p;vfield(p,1,std::stoull(room));vfield(p,4,12);sfield(p,5,"audience");sfield(p,9,"0");return outer("im_enter_room",p);}
Bytes decompress(Bytes const& in) {
    if(in.size()<2||in[0]!=0x1f||in[1]!=0x8b)return in;
    z_stream zs{};zs.next_in=(Bytef*)in.data();zs.avail_in=(uInt)in.size();
    if(inflateInit2(&zs,16+MAX_WBITS)!=Z_OK)return {};
    Bytes out;unsigned char buf[8192];int ret=Z_OK;
    while(ret==Z_OK){zs.next_out=buf;zs.avail_out=sizeof(buf);ret=inflate(&zs,Z_NO_FLUSH);size_t n=sizeof(buf)-zs.avail_out;if(out.size()+n>16*1024*1024){out.clear();break;}out.insert(out.end(),buf,buf+n);}
    inflateEnd(&zs);if(ret!=Z_STREAM_END)out.clear();return out;
}
std::string encodeComponent(std::string const& s){std::string o;char h[]="0123456789ABCDEF";for(unsigned char c:s){if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.')o.push_back(c);else{o.push_back('%');o.push_back(h[c>>4]);o.push_back(h[c&15]);}}return o;}
std::string findRoom(std::string const& user) {
    auto r=net::httpGet("https://www.tiktok.com/api-live/user/room/?aid=1988&sourceType=54&uniqueId="+encodeComponent(user),"Referer: https://www.tiktok.com/\r\n");
    if(!r.ok())return {};
    std::smatch m;std::regex p(R"rx("roomId"\s*:\s*"?([0-9]+)"?)rx");
    return std::regex_search(r.body,m,p)?m[1].str():std::string{};
}
void displayChat(Bytes const& payload,TikTokClient::ChatCallback const& cb) {
    auto chat=decode(payload);std::string message=bytesText(chat,3);
    if(message.empty())return;
    auto userBytes=Bytes{};for(auto const& f:chat)if(f.number==2&&f.isBytes){userBytes=f.bytes;break;}
    auto user=decode(userBytes);std::string name=bytesText(user,3);if(name.empty())name=bytesText(user,38);if(name.empty())name="Viewer";
    std::string login=bytesText(user,38);if(login.empty())login=name;
    cb("[TikTok] "+name+" (@"+login+"): "+message);
}
void dispatch(Bytes const& raw,TikTokClient::ChatCallback const& cb,HINTERNET ws) {
    auto frame=decode(raw);std::string type=bytesText(frame,7);if(type=="hb"||type=="ack")return;
    Bytes compressed;for(auto const& f:frame)if(f.number==8&&f.isBytes){compressed=f.bytes;break;}
    auto body=decompress(compressed);if(body.empty())return;
    auto response=decode(body);bool ack=varValue(response,9)!=0;Bytes ext;for(auto const& f:response)if(f.number==5&&f.isBytes){ext=f.bytes;break;}
    if(ack&&!ext.empty()){Bytes a; sfield(a,6,"pb");sfield(a,7,"ack");vfield(a,2,varValue(frame,2));bfield(a,8,ext);WinHttpWebSocketSend(ws,WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE,a.data(),(DWORD)a.size());}
    for(auto const& f:response)if(f.number==1&&f.isBytes){auto msg=decode(f.bytes);auto method=bytesText(msg,1);if(method.find("WebcastChatMessage")!=std::string::npos&&method.find("Emote")==std::string::npos){for(auto const& p:msg)if(p.number==2&&p.isBytes){displayChat(p.bytes,cb);break;}}}
}
}
TikTokClient::TikTokClient(ChatCallback cb):mCallback(std::move(cb)){}
TikTokClient::~TikTokClient(){stop();}
void TikTokClient::start(std::string username){stop();if(username.empty())return;mRunning=true;mThread=std::thread([this,u=std::move(username)]{run(u);});}
void TikTokClient::stop(){mRunning=false;if(mThread.joinable()){if(mThread.get_id()!=std::this_thread::get_id())mThread.join();else mThread.detach();}}
void TikTokClient::run(std::string username) {
    while(mRunning){
        std::string room=findRoom(username);
        if(room.empty()){mCallback("[TikTok] Could not find a live room for @"+username+"; retrying in 15 seconds.");for(int i=0;i<150&&mRunning;i++)std::this_thread::sleep_for(std::chrono::milliseconds(100));continue;}
        HINTERNET session=WinHttpOpen(L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) Chrome/131.0.0.0 Safari/537.36",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0);
        HINTERNET conn=nullptr,req=nullptr,ws=nullptr;
        if(session){WinHttpSetTimeouts(session,5000,5000,5000,5000);conn=WinHttpConnect(session,L"webcast-ws.tiktok.com",INTERNET_DEFAULT_HTTPS_PORT,0);}
        if(conn){std::wstring wsPath=L"/webcast/im/ws_proxy/ws_reuse_supplement/?version_code=180800&device_platform=web&cookie_enabled=true&screen_width=1920&screen_height=1080&browser_language=en-US&browser_platform=Win32&browser_name=Mozilla&browser_version=5.0&browser_online=true&app_name=tiktok_web&compress=gzip&webcast_language=en&ws_direct=1&aid=1988&live_id=12&app_language=en&client_enter=1&room_id="+std::wstring(room.begin(),room.end())+L"&identity=audience&heartbeat_duration=10000&resp_content_type=protobuf";req=WinHttpOpenRequest(conn,L"GET",wsPath.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE);}
        if(req){
            LPCWSTR hdr=L"Origin: https://www.tiktok.com\r\nReferer: https://www.tiktok.com/\r\nAccept-Language: en-US,en;q=0.9\r\n";
            if(WinHttpSetOption(req,WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET,nullptr,0)&&WinHttpSendRequest(req,hdr,(DWORD)-1,WINHTTP_NO_REQUEST_DATA,0,0,0)&&WinHttpReceiveResponse(req,nullptr)){
                ws=WinHttpWebSocketCompleteUpgrade(req,0);
            }
        }
        if(req)WinHttpCloseHandle(req);if(conn)WinHttpCloseHandle(conn);
        if(ws){
            Bytes hb=heartbeat(room),enter=enterRoom(room);
            WinHttpWebSocketSend(ws,WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE,hb.data(),(DWORD)hb.size());
            WinHttpWebSocketSend(ws,WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE,enter.data(),(DWORD)enter.size());
            auto last=std::chrono::steady_clock::now();Bytes frame;unsigned char buf[16384];
            while(mRunning){
                if(std::chrono::steady_clock::now()-last>std::chrono::seconds(10)){WinHttpWebSocketSend(ws,WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE,hb.data(),(DWORD)hb.size());last=std::chrono::steady_clock::now();}
                DWORD got=0;WINHTTP_WEB_SOCKET_BUFFER_TYPE type{};
                auto e=WinHttpWebSocketReceive(ws,buf,sizeof(buf),&got,&type);
                if(e!=NO_ERROR)break;
                if(got){frame.insert(frame.end(),buf,buf+got);if(type==WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE){dispatch(frame,mCallback,ws);frame.clear();}}
                else if(type==WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE)break;
            }
            WinHttpWebSocketClose(ws,WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS,nullptr,0);WinHttpCloseHandle(ws);
        } else if(session){mCallback("[TikTok] WebSocket connection failed; retrying.");}
        if(session)WinHttpCloseHandle(session);
        for(int i=0;i<30&&mRunning;i++)std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
}
}
