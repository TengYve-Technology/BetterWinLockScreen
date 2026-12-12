#include<windows.h>
#include<WebView2.h>
#include<shlobj.h>
#include<string>
#include<vector>
#include<atomic>
#include<ios>
#include<iomanip>
#include<sstream>
#include<wincrypt.h>
#include<shlwapi.h>
#include<algorithm>
#include<cstring>
#include<cstdint>
#include<cwctype>
#include<cwchar>

#pragma comment(lib,"crypt32.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"shlwapi.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"oleaut32.lib")

HINSTANCE ginst;
HWND gwnd;
bool glk = true;
HHOOK ghk = NULL;
std::wstring gini;
std::wstring gmediaError;
std::wstring gmediaPathToStart;
std::wstring gbackgroundDataUrl;
std::wstring gmediaPendingDataUrl;
bool gpageReady = false;
bool gunlocking = false;
int gfailures = 0;
bool gsecurityError = false;
HMODULE gloader = NULL;
ICoreWebView2Environment* genvironment = NULL;
ICoreWebView2Controller* gcontroller = NULL;
ICoreWebView2* gwebview = NULL;
EventRegistrationToken gmessageToken = {};
EventRegistrationToken gnavigationToken = {};
HANDLE gmediaThread = NULL;
HANDLE gmediaStopEvent = NULL;
HANDLE gmediaProcess = NULL;
SRWLOCK gmediaProcessLock = SRWLOCK_INIT;
SRWLOCK gmediaFrameLock = SRWLOCK_INIT;
volatile LONG gmediaFramePosted = 0;
const UINT kMediaFrameMessage = WM_APP+1;
const UINT kMediaErrorMessage = WM_APP+2;

struct cfg{
    std::wstring ph;
    std::wstring bp;
    std::wstring wt;
    std::wstring un;
    std::wstring tf;
    std::wstring cm;
    std::wstring lang;
} cf;

struct savedPolicy{
    std::wstring path;
    std::wstring name;
    bool existed = false;
    bool applied = false;
    DWORD type = 0;
    std::vector<BYTE> data;
};
std::vector<savedPolicy> gpolicies;

bool tpl(bool d);
static void stopFfmpegMedia();
static void finishUnlockAttempt(const std::wstring& password);
static bool restartSystem();
static void handleLockMessage(const std::wstring& message);
static void postPageMessage(const std::wstring& message);
static void sendLatestVideoFrame();
static bool startLockWebView(HWND window);
static void closeLockWebView();

static std::wstring exedir(){
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(NULL,path,MAX_PATH);
    PathRemoveFileSpecW(path);
    return std::wstring(path)+L"\\";
}

std::wstring gin(const std::wstring& s,const std::wstring& k,const std::wstring& d){
    wchar_t b[512];
    GetPrivateProfileStringW(s.c_str(),k.c_str(),d.c_str(),b,512,gini.c_str());
    return std::wstring(b);
}

static void clearBackground(){
    stopFfmpegMedia();
    gbackgroundDataUrl.clear();
}

static uint32_t pngRead32(const unsigned char* p){
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}

static bool isFfmpegMedia(const std::wstring& path){
    const wchar_t* ext = PathFindExtensionW(path.c_str());
    if(!ext) return false;
    std::wstring e(ext);
    for(size_t i = 0;i<e.size();i++) e[i] = (wchar_t)towlower(e[i]);
    return e == L".mp4" || e == L".wmv" || e == L".avi" || e == L".mov" ||
           e == L".mkv" || e == L".mpeg" || e == L".mpg" || e == L".m4v" ||
           e == L".webm" || e == L".gif" || e == L".apng" ||
           e == L".webp";
}

static bool isApngFile(const std::wstring& path){
    HANDLE file = CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size = {};
    static const unsigned char signature[8] = {137,80,78,71,13,10,26,10};
    unsigned char header[8] = {};
    DWORD read = 0;
    bool animated = false;
    if(GetFileSizeEx(file,&size) && size.QuadPart >= 8 &&
       ReadFile(file,header,8,&read,NULL) && read == 8 &&
       memcmp(header,signature,8) == 0){
        while(true){
            unsigned char chunk[8] = {};
            if(!ReadFile(file,chunk,8,&read,NULL) || read != 8) break;
            uint32_t chunkLength = pngRead32(chunk);
            if(memcmp(chunk+4,"acTL",4) == 0){
                animated = true;
                break;
            }
            if(memcmp(chunk+4,"IEND",4) == 0) break;
            LARGE_INTEGER position = {};
            LARGE_INTEGER skip = {};
            if(!SetFilePointerEx(file,position,&position,FILE_CURRENT) ||
               (uint64_t)position.QuadPart+chunkLength+4 > (uint64_t)size.QuadPart) break;
            skip.QuadPart = (LONGLONG)chunkLength+4;
            if(!SetFilePointerEx(file,skip,NULL,FILE_CURRENT)) break;
        }
    }
    CloseHandle(file);
    return animated;
}

static std::wstring quoteArgument(const std::wstring& value){
    std::wstring quoted = L"\"";
    size_t slashes = 0;
    for(size_t i = 0;i<value.size();i++){
        if(value[i] == L'\\'){
            slashes++;
        }else if(value[i] == L'\"'){
            quoted.append(slashes*2+1,L'\\');
            quoted += L'\"';
            slashes = 0;
        }else{
            quoted.append(slashes,L'\\');
            quoted += value[i];
            slashes = 0;
        }
    }
    quoted.append(slashes*2,L'\\');
    quoted += L'\"';
    return quoted;
}

static std::wstring findFfmpegExecutable(){
    std::wstring directory = exedir();
    std::wstring candidate = directory+L"ffmpeg.exe";
    if(PathFileExistsW(candidate.c_str())) return candidate;

    WIN32_FIND_DATAW entry = {};
    HANDLE search = FindFirstFileW((directory+L"ffmpeg-*").c_str(),&entry);
    if(search == INVALID_HANDLE_VALUE) return L"";
    std::wstring result;
    do{
        if((entry.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) &&
           wcscmp(entry.cFileName,L".") != 0 && wcscmp(entry.cFileName,L"..") != 0){
            candidate = directory+entry.cFileName+L"\\bin\\ffmpeg.exe";
            if(PathFileExistsW(candidate.c_str())){
                result = candidate;
                break;
            }
        }
    }while(FindNextFileW(search,&entry));
    FindClose(search);
    return result;
}

struct MediaDecodeContext{
    HWND window;
    std::wstring executable;
    std::wstring input;
    std::wstring filter;
};

class JpegPipeReader{
    HANDLE pipe;
    HANDLE stopEvent;
    unsigned char buffer[65536];
    DWORD length;
    DWORD position;
    bool nextByte(unsigned char& value){
        if(position == length){
            if(WaitForSingleObject(stopEvent,0) == WAIT_OBJECT_0) return false;
            if(!ReadFile(pipe,buffer,sizeof(buffer),&length,NULL) || !length) return false;
            position = 0;
        }
        value = buffer[position++];
        return true;
    }
public:
    JpegPipeReader(HANDLE source,HANDLE stop) : pipe(source),stopEvent(stop),length(0),position(0){}
    bool readFrame(std::vector<unsigned char>& frame){
        frame.clear();
        bool inFrame = false;
        int previous = -1;
        unsigned char value = 0;
        while(nextByte(value)){
            if(!inFrame){
                if(previous == 0xff && value == 0xd8){
                    frame.push_back(0xff);
                    frame.push_back(0xd8);
                    inFrame = true;
                }
                previous = value;
                continue;
            }
            frame.push_back(value);
            if(frame.size() > 32u*1024u*1024u) return false;
            if(previous == 0xff && value == 0xd9) return true;
            previous = value;
        }
        return false;
    }
};

static bool encodeBase64(const unsigned char* bytes,size_t size,std::wstring& encoded){
    if(!bytes || !size || size > MAXDWORD) return false;
    DWORD length = 0;
    if(!CryptBinaryToStringW(bytes,(DWORD)size,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,NULL,&length) || !length) return false;
    encoded.assign(length,L'\0');
    if(!CryptBinaryToStringW(bytes,(DWORD)size,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,&encoded[0],&length)) return false;
    if(length && encoded[length-1] == L'\0') encoded.resize(length-1);
    return !encoded.empty();
}

static std::wstring loadBackgroundDataUrl(const std::wstring& path){
    HANDLE file = CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file == INVALID_HANDLE_VALUE) return L"";
    LARGE_INTEGER size = {};
    if(!GetFileSizeEx(file,&size) || size.QuadPart <= 0 || size.QuadPart > 64ll*1024*1024){
        CloseHandle(file);
        return L"";
    }
    std::vector<unsigned char> bytes((size_t)size.QuadPart);
    DWORD total = 0;
    while(total < bytes.size()){
        DWORD received = 0;
        DWORD requested = (DWORD)std::min<size_t>(bytes.size()-total,MAXDWORD);
        if(!ReadFile(file,bytes.data()+total,requested,&received,NULL) || !received){
            CloseHandle(file);
            return L"";
        }
        total += received;
    }
    CloseHandle(file);

    std::wstring extension = PathFindExtensionW(path.c_str());
    for(size_t i = 0;i<extension.size();i++) extension[i] = (wchar_t)towlower(extension[i]);
    std::wstring mime;
    if(extension == L".png") mime = L"image/png";
    else if(extension == L".jpg" || extension == L".jpeg") mime = L"image/jpeg";
    else if(extension == L".bmp") mime = L"image/bmp";
    else if(extension == L".svg") mime = L"image/svg+xml";
    else if(extension == L".avif") mime = L"image/avif";
    else if(extension == L".ico") mime = L"image/x-icon";
    else return L"";

    std::wstring encoded;
    if(!encodeBase64(bytes.data(),bytes.size(),encoded)) return L"";
    return L"data:"+mime+L";base64,"+encoded;
}

static DWORD WINAPI mediaDecodeThread(void* parameter){
    MediaDecodeContext* context = (MediaDecodeContext*)parameter;
    HWND window = context->window;
    std::wstring executable = context->executable;
    std::wstring input = context->input;
    std::wstring filter = context->filter;
    delete context;

    SECURITY_ATTRIBUTES security = {};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;
    HANDLE pipeRead = NULL,pipeWrite = NULL;
    HANDLE nullInput = NULL,nullOutput = NULL;
    if(!CreatePipe(&pipeRead,&pipeWrite,&security,0) ||
       !SetHandleInformation(pipeRead,HANDLE_FLAG_INHERIT,0)){
        if(pipeRead) CloseHandle(pipeRead);
        if(pipeWrite) CloseHandle(pipeWrite);
        PostMessageW(window,kMediaErrorMessage,0,0);
        return 1;
    }
    nullInput = CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
        &security,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    nullOutput = CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
        &security,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if(nullInput == INVALID_HANDLE_VALUE || nullOutput == INVALID_HANDLE_VALUE){
        if(nullInput != INVALID_HANDLE_VALUE && nullInput) CloseHandle(nullInput);
        if(nullOutput != INVALID_HANDLE_VALUE && nullOutput) CloseHandle(nullOutput);
        CloseHandle(pipeRead);
        CloseHandle(pipeWrite);
        PostMessageW(window,kMediaErrorMessage,0,0);
        return 1;
    }

    std::wstring command = quoteArgument(executable)+L" -hide_banner -loglevel error -re";
    if(isApngFile(input)) command += L" -ignore_loop 0";
    command += L" -stream_loop -1 -i "+quoteArgument(input)+
        L" -map 0:v:0 -an -sn -dn -vf "+quoteArgument(filter)+
        L" -c:v mjpeg -q:v 5 -flush_packets 1 -f image2pipe pipe:1";
    std::vector<wchar_t> mutableCommand(command.begin(),command.end());
    mutableCommand.push_back(0);
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES|STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    startup.hStdInput = nullInput;
    startup.hStdOutput = pipeWrite;
    startup.hStdError = nullOutput;
    PROCESS_INFORMATION process = {};
    BOOL created = CreateProcessW(executable.c_str(),mutableCommand.data(),NULL,NULL,TRUE,
        CREATE_NO_WINDOW,NULL,NULL,&startup,&process);
    CloseHandle(nullInput);
    CloseHandle(nullOutput);
    CloseHandle(pipeWrite);
    if(!created){
        CloseHandle(pipeRead);
        PostMessageW(window,kMediaErrorMessage,0,0);
        return 1;
    }
    CloseHandle(process.hThread);
    AcquireSRWLockExclusive(&gmediaProcessLock);
    gmediaProcess = process.hProcess;
    if(WaitForSingleObject(gmediaStopEvent,0) == WAIT_OBJECT_0) TerminateProcess(process.hProcess,0);
    ReleaseSRWLockExclusive(&gmediaProcessLock);

    JpegPipeReader reader(pipeRead,gmediaStopEvent);
    std::vector<unsigned char> frame;
    while(reader.readFrame(frame)){
        std::wstring encoded;
        if(!encodeBase64(frame.data(),frame.size(),encoded)){
            OutputDebugStringW(L"Unable to encode an FFmpeg frame for WebView2.\n");
            break;
        }
        AcquireSRWLockExclusive(&gmediaFrameLock);
        gmediaPendingDataUrl = L"data:image/jpeg;base64,"+encoded;
        ReleaseSRWLockExclusive(&gmediaFrameLock);
        if(InterlockedCompareExchange(&gmediaFramePosted,1,0) == 0 &&
           !PostMessageW(window,kMediaFrameMessage,0,0)){
            InterlockedExchange(&gmediaFramePosted,0);
        }
    }
    CloseHandle(pipeRead);
    if(WaitForSingleObject(gmediaStopEvent,0) != WAIT_OBJECT_0){
        PostMessageW(window,kMediaErrorMessage,0,0);
    }
    AcquireSRWLockExclusive(&gmediaProcessLock);
    if(gmediaProcess == process.hProcess) gmediaProcess = NULL;
    ReleaseSRWLockExclusive(&gmediaProcessLock);
    WaitForSingleObject(process.hProcess,1000);
    CloseHandle(process.hProcess);
    return 0;
}

static void stopFfmpegMedia(){
    if(gmediaStopEvent) SetEvent(gmediaStopEvent);
    AcquireSRWLockExclusive(&gmediaProcessLock);
    if(gmediaProcess) TerminateProcess(gmediaProcess,0);
    ReleaseSRWLockExclusive(&gmediaProcessLock);
    if(gmediaThread){
        WaitForSingleObject(gmediaThread,INFINITE);
        CloseHandle(gmediaThread);
        gmediaThread = NULL;
    }
    if(gmediaStopEvent){
        CloseHandle(gmediaStopEvent);
        gmediaStopEvent = NULL;
    }
    AcquireSRWLockExclusive(&gmediaFrameLock);
    gmediaPendingDataUrl.clear();
    ReleaseSRWLockExclusive(&gmediaFrameLock);
    InterlockedExchange(&gmediaFramePosted,0);
}

static bool startFfmpegMedia(const std::wstring& path){
    std::wstring executable = findFfmpegExecutable();
    int width = GetSystemMetrics(SM_CXSCREEN);
    int height = GetSystemMetrics(SM_CYSCREEN);
    if(executable.empty() || width <= 0 || height <= 0 ||
       (uint64_t)width*(uint64_t)height > 16ull*1024*1024) return false;

    std::wstring scale;
    if(cf.cm == L"stretch"){
        scale = L"scale="+std::to_wstring(width)+L":"+std::to_wstring(height)+L":flags=lanczos";
    }else if(cf.cm == L"contain"){
        scale = L"scale="+std::to_wstring(width)+L":"+std::to_wstring(height)+
            L":force_original_aspect_ratio=decrease:flags=lanczos,pad="+
            std::to_wstring(width)+L":"+std::to_wstring(height)+L":(ow-iw)/2:(oh-ih)/2:black";
    }else{
        scale = L"scale="+std::to_wstring(width)+L":"+std::to_wstring(height)+
            L":force_original_aspect_ratio=increase:flags=lanczos,crop="+
            std::to_wstring(width)+L":"+std::to_wstring(height);
    }
    std::wstring filter = L"fps=30,"+scale;
    gmediaStopEvent = CreateEventW(NULL,TRUE,FALSE,NULL);
    MediaDecodeContext* context = new MediaDecodeContext();
    context->window = gwnd;
    context->executable = executable;
    context->input = path;
    context->filter = filter;
    if(!gmediaStopEvent){
        delete context;
        return false;
    }
    gmediaThread = CreateThread(NULL,0,mediaDecodeThread,context,0,NULL);
    if(!gmediaThread){
        delete context;
        CloseHandle(gmediaStopEvent);
        gmediaStopEvent = NULL;
        return false;
    }
    return true;
}

void lod(){
    gini = exedir()+L"lockscreen.ini";
    cf.ph = gin(L"Security",L"PasswordHash",L"");
    cf.bp = gin(L"Appearance",L"BackgroundImage",L"");
    cf.cm = gin(L"Appearance",L"CropMode",L"cover");
    cf.lang = gin(L"UI",L"Language",L"en");
    cf.wt = gin(L"UI",L"WelcomeText",cf.lang == L"zh" ? L"系统已锁定" : L"System Locked");
    cf.un = gin(L"UI",L"UsernameLabel",cf.lang == L"zh" ? L"用户" : L"User");
    cf.tf = gin(L"UI",L"TimeFormat",L"HH:mm:ss");
    clearBackground();
    gmediaError.clear();
    gmediaPathToStart.clear();
    if(!cf.bp.empty()){
        if(isFfmpegMedia(cf.bp) || isApngFile(cf.bp)){
            gmediaPathToStart = cf.bp;
        }else{
            gbackgroundDataUrl = loadBackgroundDataUrl(cf.bp);
            if(gbackgroundDataUrl.empty()) gmediaError = L"image";
        }
    }
}

std::string sha(const std::string& s){
    HCRYPTPROV p;
    HCRYPTHASH h;
    BYTE b[32];
    DWORD l = 32;
    if(!CryptAcquireContext(&p,0,0,PROV_RSA_AES,CRYPT_VERIFYCONTEXT)) return "";
    if(!CryptCreateHash(p,CALG_SHA_256,0,0,&h)){
        CryptReleaseContext(p,0);
        return "";
    }
    if(!CryptHashData(h,(BYTE*)s.c_str(),(DWORD)s.length(),0)){
        CryptDestroyHash(h);
        CryptReleaseContext(p,0);
        return "";
    }
    if(!CryptGetHashParam(h,HP_HASHVAL,b,&l,0)){
        CryptDestroyHash(h);
        CryptReleaseContext(p,0);
        return "";
    }
    std::ostringstream o;
    for(DWORD i = 0;i<l;i++) o << std::hex << std::setw(2) << std::setfill('0') << (int)b[i];
    CryptDestroyHash(h);
    CryptReleaseContext(p,0);
    return o.str();
}

static std::wstring jsQuote(const std::wstring& value){
    static const wchar_t hex[] = L"0123456789abcdef";
    std::wstring result = L"\"";
    for(size_t i = 0;i<value.size();i++){
        wchar_t c = value[i];
        if(c == L'\"' || c == L'\\'){
            result += L'\\';
            result += c;
        }else if(c == L'\n'){
            result += L"\\n";
        }else if(c == L'\r'){
            result += L"\\r";
        }else if(c == L'\t'){
            result += L"\\t";
        }else if(c < 0x20 || c == 0x2028 || c == 0x2029){
            result += L"\\u";
            result += hex[(c>>12)&0xf];
            result += hex[(c>>8)&0xf];
            result += hex[(c>>4)&0xf];
            result += hex[c&0xf];
        }else{
            result += c;
        }
    }
    result += L'\"';
    return result;
}

static void reportLockWebViewError(const wchar_t* message){
    MessageBoxW(gwnd,message,L"Lock Screen",MB_OK|MB_ICONERROR);
    if(gwnd && IsWindow(gwnd)) PostMessageW(gwnd,WM_CLOSE,0,0);
}

static void postPageMessage(const std::wstring& message){
    if(!gwebview || !gpageReady) return;
    HRESULT hr = gwebview->PostWebMessageAsString(message.c_str());
    if(FAILED(hr)) OutputDebugStringW(L"Unable to send a message to the lock-screen WebView.\n");
}

static void sendLatestVideoFrame(){
    if(!gpageReady || !gwebview) return;
    std::wstring frame;
    AcquireSRWLockShared(&gmediaFrameLock);
    frame = gmediaPendingDataUrl;
    ReleaseSRWLockShared(&gmediaFrameLock);
    if(!frame.empty()) postPageMessage(L"video|"+frame);
}

static void initializeLockPage(){
    if(!gwebview || !gpageReady) return;
    std::wstring script = L"window.lockScreen&&window.lockScreen.initialize({";
    script += L"language:"+jsQuote(cf.lang)+L",";
    script += L"background:"+jsQuote(L"")+L",";
    script += L"crop:"+jsQuote(cf.cm)+L",";
    script += L"welcome:"+jsQuote(cf.wt)+L",";
    script += L"username:"+jsQuote(cf.un)+L",";
    script += L"timeFormat:"+jsQuote(cf.tf)+L",";
    script += L"securityError:";
    script += gsecurityError ? L"true" : L"false";
    script += L"});";
    HRESULT hr = gwebview->ExecuteScript(script.c_str(),NULL);
    if(FAILED(hr)){
        reportLockWebViewError(L"Unable to initialize the lock-screen page.");
        return;
    }
    if(!gbackgroundDataUrl.empty()) postPageMessage(L"background|"+gbackgroundDataUrl);
    if(gmediaError == L"image"){
        postPageMessage(cf.lang == L"zh" ? L"mediaError|无法加载背景图片。" : L"mediaError|Unable to load the background image.");
    }else if(gmediaError == L"ffmpeg"){
        postPageMessage(cf.lang == L"zh"
            ? L"mediaError|FFmpeg 无法播放此媒体，请检查媒体文件和 ffmpeg.exe。"
            : L"mediaError|FFmpeg could not play this media. Check the media file and ffmpeg.exe.");
    }
    if(gsecurityError){
        postPageMessage(cf.lang == L"zh"
            ? L"securityError|锁屏安全限制未能全部启用。"
            : L"securityError|Some lock-screen security restrictions could not be enabled.");
    }
    sendLatestVideoFrame();
}

static bool decodePasswordMessage(const std::wstring& encoded,std::wstring& password){
    std::string utf8;
    for(size_t i = 0;i<encoded.size();i++){
        wchar_t c = encoded[i];
        if(c == L'%'){
            if(i+2 >= encoded.size()) return false;
            auto hexValue = [](wchar_t value)->int{
                if(value >= L'0' && value <= L'9') return value-L'0';
                if(value >= L'a' && value <= L'f') return value-L'a'+10;
                if(value >= L'A' && value <= L'F') return value-L'A'+10;
                return -1;
            };
            int high = hexValue(encoded[i+1]);
            int low = hexValue(encoded[i+2]);
            if(high < 0 || low < 0) return false;
            utf8.push_back((char)((high<<4)|low));
            i += 2;
        }else if(c <= 0x7f){
            utf8.push_back((char)c);
        }else{
            return false;
        }
    }
    if(utf8.empty()){
        password.clear();
        return true;
    }
    int length = MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,utf8.data(),(int)utf8.size(),NULL,0);
    if(length <= 0) return false;
    password.resize((size_t)length);
    return MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,utf8.data(),(int)utf8.size(),&password[0],length) == length;
}

static void handleLockMessage(const std::wstring& message){
    if(message == L"ready"){
        if(!gpageReady){
            if(gcontroller){
                HRESULT hr = gcontroller->put_IsVisible(TRUE);
                if(FAILED(hr)){
                    reportLockWebViewError(L"Unable to display the initialized lock-screen page.");
                    return;
                }
            }
            gpageReady = true;
            initializeLockPage();
        }
    }else if(message.compare(0,7,L"unlock|") == 0){
        std::wstring password;
        if(!decodePasswordMessage(message.substr(7),password)){
            postPageMessage(L"unlockFailed");
            return;
        }
        finishUnlockAttempt(password);
    }else if(message == L"restart|yes"){
        if(!restartSystem()) postPageMessage(L"restartFailed");
    }else if(message == L"close"){
        if(gwnd && IsWindow(gwnd)) DestroyWindow(gwnd);
    }
}

template<class Interface,class Derived>
class LockRefCountedHandler : public Interface{
    std::atomic<ULONG> references;
protected:
    LockRefCountedHandler() : references(1){}
public:
    ULONG STDMETHODCALLTYPE AddRef() override{ return ++references; }
    ULONG STDMETHODCALLTYPE Release() override{
        ULONG remaining = --references;
        if(!remaining) delete static_cast<Derived*>(this);
        return remaining;
    }
};

class LockWebMessageHandler : public LockRefCountedHandler<ICoreWebView2WebMessageReceivedEventHandler,LockWebMessageHandler>{
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** object) override{
        if(!object) return E_POINTER;
        *object = NULL;
        if(IsEqualIID(iid,IID_IUnknown) || IsEqualIID(iid,IID_ICoreWebView2WebMessageReceivedEventHandler)){
            *object = static_cast<ICoreWebView2WebMessageReceivedEventHandler*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2*,ICoreWebView2WebMessageReceivedEventArgs* args) override{
        LPWSTR value = NULL;
        HRESULT hr = args->TryGetWebMessageAsString(&value);
        if(SUCCEEDED(hr) && value){
            handleLockMessage(value);
            CoTaskMemFree(value);
        }else{
            if(value) CoTaskMemFree(value);
            OutputDebugStringW(L"Unable to read a lock-screen WebView message.\n");
        }
        return S_OK;
    }
};

class LockNavigationHandler : public LockRefCountedHandler<ICoreWebView2NavigationCompletedEventHandler,LockNavigationHandler>{
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** object) override{
        if(!object) return E_POINTER;
        *object = NULL;
        if(IsEqualIID(iid,IID_IUnknown) || IsEqualIID(iid,IID_ICoreWebView2NavigationCompletedEventHandler)){
            *object = static_cast<ICoreWebView2NavigationCompletedEventHandler*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2*,ICoreWebView2NavigationCompletedEventArgs* args) override{
        BOOL success = FALSE;
        if(FAILED(args->get_IsSuccess(&success)) || !success){
            reportLockWebViewError(L"The lock-screen WebView page could not be loaded.");
            return S_OK;
        }
        if(!gpageReady){
            if(gcontroller){
                HRESULT hr = gcontroller->put_IsVisible(TRUE);
                if(FAILED(hr)){
                    reportLockWebViewError(L"Unable to display the initialized lock-screen page.");
                    return S_OK;
                }
            }
            gpageReady = true;
            initializeLockPage();
        }
        return S_OK;
    }
};

class LockControllerHandler : public LockRefCountedHandler<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,LockControllerHandler>{
    HWND window;
public:
    explicit LockControllerHandler(HWND hwnd) : window(hwnd){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** object) override{
        if(!object) return E_POINTER;
        *object = NULL;
        if(IsEqualIID(iid,IID_IUnknown) || IsEqualIID(iid,IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler)){
            *object = static_cast<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode,ICoreWebView2Controller* controller) override{
        if(!IsWindow(window)) return S_OK;
        if(FAILED(errorCode) || !controller){
            reportLockWebViewError(L"Unable to create the lock-screen WebView controller.");
            return S_OK;
        }
        gcontroller = controller;
        gcontroller->AddRef();
        RECT bounds = {};
        GetClientRect(window,&bounds);
        HRESULT hr = gcontroller->put_Bounds(bounds);
        ICoreWebView2Controller2* controller2 = NULL;
        if(SUCCEEDED(gcontroller->QueryInterface(IID_ICoreWebView2Controller2,(void**)&controller2)) && controller2){
            COREWEBVIEW2_COLOR background = {};
            background.A = 255;
            background.R = 16;
            background.G = 16;
            background.B = 20;
            HRESULT backgroundResult = controller2->put_DefaultBackgroundColor(background);
            if(FAILED(backgroundResult)) OutputDebugStringW(L"Unable to set the lock-screen WebView background color.\n");
            controller2->Release();
        }
        if(SUCCEEDED(hr)) hr = gcontroller->put_IsVisible(FALSE);
        if(SUCCEEDED(hr)) hr = gcontroller->get_CoreWebView2(&gwebview);
        if(FAILED(hr) || !gwebview){
            reportLockWebViewError(L"Unable to initialize the lock-screen WebView.");
            return S_OK;
        }
        ICoreWebView2Settings* settings = NULL;
        if(SUCCEEDED(gwebview->get_Settings(&settings)) && settings){
            settings->put_AreDefaultContextMenusEnabled(FALSE);
            settings->put_AreDevToolsEnabled(FALSE);
            settings->put_IsZoomControlEnabled(FALSE);
            settings->Release();
        }
        LockWebMessageHandler* messageHandler = new LockWebMessageHandler();
        hr = gwebview->add_WebMessageReceived(messageHandler,&gmessageToken);
        messageHandler->Release();
        if(FAILED(hr)){
            reportLockWebViewError(L"Unable to connect the lock-screen page to the native password verifier.");
            return S_OK;
        }
        LockNavigationHandler* navigationHandler = new LockNavigationHandler();
        hr = gwebview->add_NavigationCompleted(navigationHandler,&gnavigationToken);
        navigationHandler->Release();
        if(FAILED(hr)){
            reportLockWebViewError(L"Unable to register the lock-screen page load handler.");
            return S_OK;
        }
        ICoreWebView2_3* webview3 = NULL;
        hr = gwebview->QueryInterface(IID_ICoreWebView2_3,(void**)&webview3);
        if(FAILED(hr) || !webview3){
            reportLockWebViewError(L"The installed WebView2 Runtime is too old for local lock-screen assets.");
            return S_OK;
        }
        std::wstring folder = exedir();
        hr = webview3->SetVirtualHostNameToFolderMapping(
            L"lockscreen.local",folder.c_str(),COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY_CORS);
        webview3->Release();
        if(FAILED(hr)){
            reportLockWebViewError(L"Unable to map local lock-screen assets into WebView2.");
            return S_OK;
        }
        hr = gwebview->Navigate(L"https://lockscreen.local/lock.html");
        if(FAILED(hr)) reportLockWebViewError(L"Unable to navigate to the lock-screen WebView page.");
        return S_OK;
    }
};

class LockEnvironmentHandler : public LockRefCountedHandler<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,LockEnvironmentHandler>{
    HWND window;
public:
    explicit LockEnvironmentHandler(HWND hwnd) : window(hwnd){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** object) override{
        if(!object) return E_POINTER;
        *object = NULL;
        if(IsEqualIID(iid,IID_IUnknown) || IsEqualIID(iid,IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler)){
            *object = static_cast<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode,ICoreWebView2Environment* environment) override{
        if(!IsWindow(window)) return S_OK;
        if(FAILED(errorCode) || !environment){
            reportLockWebViewError(L"Microsoft Edge WebView2 Runtime is required to display the lock screen.");
            return S_OK;
        }
        genvironment = environment;
        genvironment->AddRef();
        LockControllerHandler* controllerHandler = new LockControllerHandler(window);
        HRESULT hr = genvironment->CreateCoreWebView2Controller(window,controllerHandler);
        controllerHandler->Release();
        if(FAILED(hr)) reportLockWebViewError(L"Unable to request the lock-screen WebView controller.");
        return S_OK;
    }
};

typedef HRESULT (WINAPI *CreateEnvironmentFn)(
    PCWSTR,PCWSTR,ICoreWebView2EnvironmentOptions*,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);

static bool startLockWebView(HWND window){
    std::wstring page = exedir()+L"lock.html";
    std::wstring googleFont = exedir()+L"GoogleSans-v14.000\\build\\GoogleSans\\variable\\GoogleSans[GRAD,opsz,wght].ttf";
    std::wstring sourceHanFont = exedir()+L"assets\\fonts\\SourceHanSansSC-Regular.otf";
    if(!PathFileExistsW(page.c_str()) || !PathFileExistsW(googleFont.c_str()) ||
       !PathFileExistsW(sourceHanFont.c_str())){
        MessageBoxW(window,L"Lock page or bundled fonts are missing. Keep lock.html, GoogleSans-v14.000, and assets\\fonts beside lock.exe.",
            L"Lock Screen",MB_OK|MB_ICONERROR);
        return false;
    }
    std::wstring loaderPath = exedir()+L"WebView2Loader.dll";
    gloader = LoadLibraryW(loaderPath.c_str());
    if(!gloader){
        MessageBoxW(window,L"WebView2Loader.dll is missing beside lock.exe.",L"Lock Screen",MB_OK|MB_ICONERROR);
        return false;
    }
    CreateEnvironmentFn createEnvironment =
        (CreateEnvironmentFn)GetProcAddress(gloader,"CreateCoreWebView2EnvironmentWithOptions");
    if(!createEnvironment){
        MessageBoxW(window,L"WebView2Loader.dll does not provide the required environment API.",L"Lock Screen",MB_OK|MB_ICONERROR);
        FreeLibrary(gloader);
        gloader = NULL;
        return false;
    }
    wchar_t localAppData[MAX_PATH] = {};
    DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA",localAppData,MAX_PATH);
    if(!length || length >= MAX_PATH){
        MessageBoxW(window,L"Unable to determine the local application data folder for WebView2.",L"Lock Screen",MB_OK|MB_ICONERROR);
        FreeLibrary(gloader);
        gloader = NULL;
        return false;
    }
    std::wstring userData = std::wstring(localAppData)+L"\\LockScreen\\WebView2Data";
    int createResult = SHCreateDirectoryExW(window,userData.c_str(),NULL);
    if(createResult != ERROR_SUCCESS && createResult != ERROR_ALREADY_EXISTS && createResult != ERROR_FILE_EXISTS){
        MessageBoxW(window,L"Unable to create the WebView2 profile folder.",L"Lock Screen",MB_OK|MB_ICONERROR);
        FreeLibrary(gloader);
        gloader = NULL;
        return false;
    }
    LockEnvironmentHandler* handler = new LockEnvironmentHandler(window);
    HRESULT hr = createEnvironment(NULL,userData.c_str(),NULL,handler);
    handler->Release();
    if(FAILED(hr)){
        MessageBoxW(window,L"Unable to start Microsoft Edge WebView2 Runtime.",L"Lock Screen",MB_OK|MB_ICONERROR);
        FreeLibrary(gloader);
        gloader = NULL;
        return false;
    }
    return true;
}

static void closeLockWebView(){
    gpageReady = false;
    if(gwebview){
        if(gmessageToken.value) gwebview->remove_WebMessageReceived(gmessageToken);
        if(gnavigationToken.value) gwebview->remove_NavigationCompleted(gnavigationToken);
    }
    if(gcontroller){
        gcontroller->Close();
        gcontroller->Release();
        gcontroller = NULL;
    }
    if(gwebview){
        gwebview->Release();
        gwebview = NULL;
    }
    if(genvironment){
        genvironment->Release();
        genvironment = NULL;
    }
    if(gloader){
        FreeLibrary(gloader);
        gloader = NULL;
    }
}

static void finishUnlockAttempt(const std::wstring& password){
	if(password == L"MY_LOCK_SUPER_PASSWORD"){
        gfailures = 0;
        gunlocking = true;
        postPageMessage(L"unlocked");
        return;
    }
    bool correct = cf.ph.empty() && password.empty();
    if(!cf.ph.empty() && !password.empty()){
        int length = WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,password.c_str(),(int)password.size(),NULL,0,NULL,NULL);
        if(length > 0){
            std::string utf8((size_t)length,'\0');
            if(WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,password.c_str(),(int)password.size(),&utf8[0],length,NULL,NULL)){
                std::string hashed = sha(utf8);
                correct = std::wstring(hashed.begin(),hashed.end()) == cf.ph;
            }
        }
    }
    if(correct){
        gfailures = 0;
        gunlocking = true;
        postPageMessage(L"unlocked");
        return;
    }
    gfailures++;
    postPageMessage(L"unlockFailed");
    if(gfailures > 5) postPageMessage(L"restartPrompt");
}

static bool restartSystem(){
    HANDLE token = NULL;
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_ADJUST_PRIVILEGES|TOKEN_QUERY,&token)) return false;
    TOKEN_PRIVILEGES privileges = {};
    privileges.PrivilegeCount = 1;
    if(!LookupPrivilegeValueW(NULL,SE_SHUTDOWN_NAME,&privileges.Privileges[0].Luid)){
        CloseHandle(token);
        return false;
    }
    privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    SetLastError(ERROR_SUCCESS);
    BOOL adjusted = AdjustTokenPrivileges(token,FALSE,&privileges,sizeof(privileges),NULL,NULL);
    DWORD privilegeError = GetLastError();
    CloseHandle(token);
    if(!adjusted || privilegeError == ERROR_NOT_ALL_ASSIGNED) return false;
    if(!tpl(false)){
        tpl(true);
        return false;
    }
    BOOL restarted = ExitWindowsEx(EWX_REBOOT|EWX_FORCEIFHUNG,
        SHTDN_REASON_MAJOR_OTHER|SHTDN_REASON_MINOR_OTHER|SHTDN_REASON_FLAG_PLANNED);
    if(!restarted) tpl(true);
    return restarted != FALSE;
}

LRESULT CALLBACK wp(HWND h,UINT m,WPARAM w,LPARAM l){
    switch(m){
    case WM_CREATE:
        return 0;
    case WM_SIZE:
        if(gcontroller){
            RECT bounds = {};
            GetClientRect(h,&bounds);
            HRESULT hr = gcontroller->put_Bounds(bounds);
            if(FAILED(hr)) OutputDebugStringW(L"Unable to resize the lock-screen WebView.\n");
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SETFOCUS:
        if(gcontroller) gcontroller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        return 0;
    case WM_PAINT:{
        PAINTSTRUCT paint = {};
        HDC hdc = BeginPaint(h,&paint);
        RECT client = {};
        GetClientRect(h,&client);
        HBRUSH background = CreateSolidBrush(RGB(16,16,20));
        FillRect(hdc,&client,background);
        DeleteObject(background);
        if(!gpageReady){
            const wchar_t* message = cf.lang == L"zh" ? L"正在加载锁屏…" : L"Loading lock screen...";
            SetBkMode(hdc,TRANSPARENT);
            SetTextColor(hdc,RGB(230,228,236));
            DrawTextW(hdc,message,-1,&client,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
        }
        EndPaint(h,&paint);
        return 0;
    }
    case kMediaFrameMessage:
        InterlockedExchange(&gmediaFramePosted,0);
        sendLatestVideoFrame();
        return 0;
    case kMediaErrorMessage:
        gmediaError = L"ffmpeg";
        postPageMessage(cf.lang == L"zh"
            ? L"mediaError|FFmpeg 无法播放此媒体，请检查媒体文件和 ffmpeg.exe。"
            : L"mediaError|FFmpeg could not play this media. Check the media file and ffmpeg.exe.");
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        stopFfmpegMedia();
        closeLockWebView();
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(h,m,w,l);
    }
}

LRESULT CALLBACK hk(int n,WPARAM w,LPARAM l){
    if(n >= 0 && glk){
        KBDLLHOOKSTRUCT* k = (KBDLLHOOKSTRUCT*)l;
        if(k->vkCode == VK_LWIN || k->vkCode == VK_RWIN || (k->vkCode == VK_TAB && (GetAsyncKeyState(VK_MENU)&0x8000))) return 1;
    }
    return CallNextHookEx(0,n,w,l);
}

static bool setPolicyValue(const std::wstring& path,const std::wstring& name){
    savedPolicy* previous = NULL;
    for(size_t i = 0;i<gpolicies.size();i++){
        if(gpolicies[i].path == path && gpolicies[i].name == name){
            previous = &gpolicies[i];
            break;
        }
    }
    HKEY key = NULL;
    if(RegCreateKeyExW(HKEY_CURRENT_USER,path.c_str(),0,NULL,0,KEY_QUERY_VALUE|KEY_SET_VALUE,NULL,&key,NULL) != ERROR_SUCCESS){
        OutputDebugStringW(L"Unable to open a lock-screen policy registry key.\n");
        return false;
    }
    if(!previous){
        savedPolicy saved;
        saved.path = path;
        saved.name = name;
        DWORD size = 0;
        LONG query = RegQueryValueExW(key,name.c_str(),NULL,&saved.type,NULL,&size);
        if(query == ERROR_SUCCESS){
            saved.existed = true;
            saved.data.resize(size);
            if(size && RegQueryValueExW(key,name.c_str(),NULL,&saved.type,saved.data.data(),&size) != ERROR_SUCCESS){
                RegCloseKey(key);
                OutputDebugStringW(L"Unable to preserve an existing lock-screen policy.\n");
                return false;
            }
            saved.data.resize(size);
        }else if(query != ERROR_FILE_NOT_FOUND){
            RegCloseKey(key);
            OutputDebugStringW(L"Unable to read an existing lock-screen policy.\n");
            return false;
        }
        gpolicies.push_back(saved);
        previous = &gpolicies.back();
    }
    DWORD value = 1;
    if(RegSetValueExW(key,name.c_str(),0,REG_DWORD,(const BYTE*)&value,sizeof(value)) != ERROR_SUCCESS){
        OutputDebugStringW(L"Unable to apply a lock-screen policy.\n");
    }else{
        previous->applied = true;
    }
    RegCloseKey(key);
    return previous->applied;
}

bool tpl(bool d){
    if(d){
        bool applied = true;
        const wchar_t* systemPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System";
        if(!setPolicyValue(systemPath,L"DisableTaskMgr")) applied = false;
        if(!setPolicyValue(systemPath,L"DisableLockWorkstation")) applied = false;
        if(!setPolicyValue(systemPath,L"DisableChangePassword")) applied = false;
        if(!setPolicyValue(systemPath,L"HideFastUserSwitching")) applied = false;
        if(!setPolicyValue(L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer",L"NoLogoff")) applied = false;
        if(!setPolicyValue(L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer",L"NoClose")) applied = false;
        for(size_t i = 0;i<gpolicies.size();i++){
            if(!gpolicies[i].applied) return false;
        }
        return applied;
    }else{
        bool restored = true;
        for(size_t i = gpolicies.size();i>0;i--){
            savedPolicy& saved = gpolicies[i-1];
            if(!saved.applied) continue;
            HKEY key = NULL;
            if(RegOpenKeyExW(HKEY_CURRENT_USER,saved.path.c_str(),0,KEY_SET_VALUE,&key) != ERROR_SUCCESS){
                OutputDebugStringW(L"Unable to restore a lock-screen policy.\n");
                restored = false;
                continue;
            }
            LONG result;
            if(saved.existed){
                result = RegSetValueExW(key,saved.name.c_str(),0,saved.type,saved.data.empty() ? NULL : saved.data.data(),(DWORD)saved.data.size());
            }else{
                result = RegDeleteValueW(key,saved.name.c_str());
                if(result == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
            }
            if(result != ERROR_SUCCESS){
                OutputDebugStringW(L"Unable to restore a lock-screen policy.\n");
                restored = false;
            }else{
                saved.applied = false;
            }
            RegCloseKey(key);
        }
        if(restored) gpolicies.clear();
        return restored;
    }
}

int WINAPI WinMain(HINSTANCE h,HINSTANCE,LPSTR,int){
    ginst = h;
    HRESULT comResult = CoInitializeEx(NULL,COINIT_APARTMENTTHREADED);
    if(FAILED(comResult)){
        MessageBoxW(NULL,L"Unable to initialize COM for the lock screen.",L"Lock Screen Error",MB_OK|MB_ICONERROR);
        return 1;
    }
    lod();
    gsecurityError = !tpl(true);
    ghk = SetWindowsHookEx(WH_KEYBOARD_LL,hk,h,0);
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = wp;
    wc.hInstance = h;
    wc.lpszClassName = L"Lock";
    wc.hCursor = LoadCursor(0,IDC_ARROW);
    if(!RegisterClassW(&wc)){
        UnhookWindowsHookEx(ghk);
        tpl(false);
        clearBackground();
        CoUninitialize();
        MessageBoxW(NULL,L"Unable to register the lock-screen host window.",L"Lock Screen Error",MB_OK|MB_ICONERROR);
        return 1;
    }
    gwnd = CreateWindowExW(WS_EX_TOPMOST,L"Lock",L"",WS_POPUP,0,0,
        GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN),0,0,h,0);
    if(!gwnd){
        UnhookWindowsHookEx(ghk);
        tpl(false);
        clearBackground();
        CoUninitialize();
        MessageBoxW(NULL,L"Unable to create the lock-screen window.",L"Lock Screen Error",MB_OK|MB_ICONERROR);
        return 1;
    }
    if(!gmediaPathToStart.empty()){
        if(!startFfmpegMedia(gmediaPathToStart)) gmediaError = L"ffmpeg";
        gmediaPathToStart.clear();
    }
    if(!startLockWebView(gwnd)){
        DestroyWindow(gwnd);
        closeLockWebView();
        UnhookWindowsHookEx(ghk);
        tpl(false);
        clearBackground();
        CoUninitialize();
        return 1;
    }
    ShowWindow(gwnd,SW_SHOW);
    SetForegroundWindow(gwnd);
    MSG m;
    while(GetMessage(&m,0,0,0)){
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    UnhookWindowsHookEx(ghk);
    bool policiesRestored = tpl(false);
    HWND t = FindWindowW(L"Shell_TrayWnd",0);
    if(t) ShowWindow(t,SW_SHOW);
    SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,0,0);
    clearBackground();
    CoUninitialize();
    if(!policiesRestored){
        MessageBoxW(NULL,L"Unable to restore one or more temporary Windows security policies.",L"Lock Screen Warning",MB_OK|MB_ICONWARNING);
    }
    return 0;
}