#include<windows.h>
#include<commctrl.h>
#include<shlobj.h>
#include<shlwapi.h>
#include<wincrypt.h>
#include<WebView2.h>
#include<string>
#include<vector>
#include<atomic>
#include<sstream>
#include<iomanip>
#include<algorithm>
#include<cwchar>

#pragma comment(lib,"crypt32.lib")
#pragma comment(lib,"comctl32.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"oleaut32.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"shlwapi.lib")

HINSTANCE ginst;
HWND gwnd;
HMODULE gloader;
ICoreWebView2Environment* genvironment;
ICoreWebView2Controller* gcontroller;
ICoreWebView2* gwebview;
EventRegistrationToken gmessageToken = {};
EventRegistrationToken gnavigationToken = {};
std::wstring gini;
bool gsettingsSent = false;

typedef HRESULT (WINAPI *CreateEnvironmentFn)(
    PCWSTR,PCWSTR,ICoreWebView2EnvironmentOptions*,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);

std::wstring exedir(){
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(NULL,path,MAX_PATH);
    PathRemoveFileSpecW(path);
    return std::wstring(path)+L"\\";
}

void reportError(const wchar_t* message){
    if(gwnd && IsWindow(gwnd)) MessageBoxW(gwnd,message,L"Lock Screen Configurator",MB_OK|MB_ICONERROR);
    else MessageBoxW(NULL,message,L"Lock Screen Configurator",MB_OK|MB_ICONERROR);
}

std::wstring readIni(const wchar_t* section,const wchar_t* key,const wchar_t* fallback){
    wchar_t value[2048] = {};
    GetPrivateProfileStringW(section,key,fallback,value,(DWORD)(sizeof(value)/sizeof(value[0])),gini.c_str());
    return value;
}

std::string hashUtf8(const std::string& value){
    HCRYPTPROV provider = 0;
    HCRYPTHASH hash = 0;
    BYTE bytes[32] = {};
    DWORD length = sizeof(bytes);
    if(!CryptAcquireContextW(&provider,NULL,NULL,PROV_RSA_AES,CRYPT_VERIFYCONTEXT)) return "";
    if(!CryptCreateHash(provider,CALG_SHA_256,0,0,&hash)){
        CryptReleaseContext(provider,0);
        return "";
    }
    if(!CryptHashData(hash,(BYTE*)value.data(),(DWORD)value.size(),0) ||
       !CryptGetHashParam(hash,HP_HASHVAL,bytes,&length,0)){
        CryptDestroyHash(hash);
        CryptReleaseContext(provider,0);
        return "";
    }
    std::ostringstream result;
    for(DWORD i = 0;i<length;i++) result << std::hex << std::setw(2) << std::setfill('0') << (unsigned int)bytes[i];
    CryptDestroyHash(hash);
    CryptReleaseContext(provider,0);
    return result.str();
}

std::wstring hashPassword(const std::wstring& password){
    int length = WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,password.c_str(),(int)password.size(),NULL,0,NULL,NULL);
    if(length < 0 || (!password.empty() && length == 0)) return L"";
    std::string utf8((size_t)length,'\0');
    if(length && !WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,password.c_str(),(int)password.size(),&utf8[0],length,NULL,NULL)) return L"";
    std::string hash = hashUtf8(utf8);
    return std::wstring(hash.begin(),hash.end());
}

std::wstring jsQuote(const std::wstring& value){
    static const wchar_t hex[] = L"0123456789abcdef";
    std::wstring out = L"\"";
    for(size_t i = 0;i<value.size();i++){
        wchar_t c = value[i];
        if(c == L'\"' || c == L'\\'){
            out += L'\\';
            out += c;
        }else if(c == L'\n'){
            out += L"\\n";
        }else if(c == L'\r'){
            out += L"\\r";
        }else if(c == L'\t'){
            out += L"\\t";
        }else if(c < 0x20 || c == 0x2028 || c == 0x2029){
            out += L"\\u";
            out += hex[(c>>12)&0xf];
            out += hex[(c>>8)&0xf];
            out += hex[(c>>4)&0xf];
            out += hex[c&0xf];
        }else{
            out += c;
        }
    }
    out += L'\"';
    return out;
}

void sendSettings(){
    if(!gwebview || gsettingsSent) return;
    std::wstring language = readIni(L"UI",L"Language",L"en");
    wchar_t existingHash[256] = {};
    GetPrivateProfileStringW(L"Security",L"PasswordHash",L"",existingHash,256,gini.c_str());
    bool hasPassword = existingHash[0] != 0;
    std::wstring script = L"window.applySettings&&window.applySettings({";
    script += L"background:"+jsQuote(readIni(L"Appearance",L"BackgroundImage",L""))+L",";
    script += L"crop:"+jsQuote(readIni(L"Appearance",L"CropMode",L"cover"))+L",";
    script += L"welcome:"+jsQuote(readIni(L"UI",L"WelcomeText",language == L"zh" ? L"系统已锁定" : L"System Locked"))+L",";
    script += L"username:"+jsQuote(readIni(L"UI",L"UsernameLabel",language == L"zh" ? L"用户" : L"User"))+L",";
    script += L"timeFormat:"+jsQuote(readIni(L"UI",L"TimeFormat",L"HH:mm:ss"))+L",";
    script += L"timeFont:"+jsQuote(readIni(L"UI",L"FontNameTime",L"Google Sans"))+L",";
    script += L"infoFont:"+jsQuote(readIni(L"UI",L"FontNameInfo",language == L"zh" ? L"Source Han Sans SC" : L"Google Sans"))+L",";
    script += L"language:"+jsQuote(language)+L",";
    script += L"hasPassword:";
    script += hasPassword ? L"true" : L"false";
    script += L"});";
    HRESULT hr = gwebview->ExecuteScript(script.c_str(),NULL);
    if(FAILED(hr)){
        reportError(L"Unable to load the saved configuration into the settings page.");
        return;
    }
    gsettingsSent = true;
}

bool decodeComponent(const std::wstring& encoded,std::wstring& decoded){
    std::string bytes;
    for(size_t i = 0;i<encoded.size();i++){
        wchar_t c = encoded[i];
        if(c == L'%'){
            if(i+2 >= encoded.size()) return false;
            auto hexValue = [](wchar_t d)->int{
                if(d >= L'0' && d <= L'9') return d-L'0';
                if(d >= L'a' && d <= L'f') return d-L'a'+10;
                if(d >= L'A' && d <= L'F') return d-L'A'+10;
                return -1;
            };
            int high = hexValue(encoded[i+1]);
            int low = hexValue(encoded[i+2]);
            if(high < 0 || low < 0) return false;
            bytes.push_back((char)((high<<4)|low));
            i += 2;
        }else if(c <= 0x7f){
            bytes.push_back((char)c);
        }else{
            return false;
        }
    }
    if(bytes.empty()){
        decoded.clear();
        return true;
    }
    int length = MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),(int)bytes.size(),NULL,0);
    if(length <= 0) return false;
    decoded.resize((size_t)length);
    return MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),(int)bytes.size(),&decoded[0],length) == length;
}

bool parseSaveMessage(const std::wstring& message,std::vector<std::wstring>& values){
    if(message.compare(0,5,L"save|") != 0) return false;
    size_t start = 5;
    while(start <= message.size()){
        size_t end = message.find(L'|',start);
        if(end == std::wstring::npos) end = message.size();
        std::wstring value;
        if(!decodeComponent(message.substr(start,end-start),value)) return false;
        values.push_back(value);
        if(end == message.size()) break;
        start = end+1;
    }
    return values.size() == 10;
}

bool saveSettings(const std::vector<std::wstring>& values){
    const wchar_t* cropModes[] = {L"cover",L"contain",L"zoom",L"stretch"};
    if(std::find(std::begin(cropModes),std::end(cropModes),values[2]) == std::end(cropModes)) return false;
    if(values[8] != L"en" && values[8] != L"zh") return false;
    if(values[9] != L"keep" && values[9] != L"set" && values[9] != L"clear") return false;

    wchar_t existingHash[256] = {};
    GetPrivateProfileStringW(L"Security",L"PasswordHash",L"",existingHash,256,gini.c_str());
    bool hasPassword = existingHash[0] != 0;

    std::wstring passwordHash;
    if(values[9] == L"set"){
        if(values[0].empty()){
            if(gwebview) gwebview->PostWebMessageAsString(L"error|Empty passwords are not allowed. Enter a password before saving.");
            return false;
        }
        passwordHash = hashPassword(values[0]);
        if(passwordHash.empty()){
            if(gwebview) gwebview->PostWebMessageAsString(L"error|Unable to hash the password. Check the system cryptography service.");
            return false;
        }
    }else if(values[9] == L"clear"){
        if(gwebview) gwebview->PostWebMessageAsString(L"error|Empty passwords are not allowed. Enter a password before saving.");
        return false;
    }else if(values[9] == L"keep"){
        if(!hasPassword){
            if(gwebview) gwebview->PostWebMessageAsString(L"error|A lock password is required. Enter a password before saving.");
            return false;
        }
    }

    bool ok = true;
    auto write = [&](const wchar_t* section,const wchar_t* key,const std::wstring& value){
        if(!WritePrivateProfileStringW(section,key,value.c_str(),gini.c_str())) ok = false;
    };
    if(values[9] == L"set"){
        write(L"Security",L"PasswordHash",passwordHash);
    }
    write(L"Appearance",L"BackgroundImage",values[1]);
    write(L"Appearance",L"CropMode",values[2]);
    write(L"UI",L"WelcomeText",values[3]);
    write(L"UI",L"UsernameLabel",values[4]);
    write(L"UI",L"TimeFormat",values[5]);
    write(L"UI",L"FontNameTime",values[6]);
    write(L"UI",L"FontNameInfo",values[7]);
    write(L"UI",L"Language",values[8]);
    return ok;
}

std::wstring chooseMediaFile(){
    OPENFILENAMEW dialog = {};
    wchar_t path[32768] = {};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = gwnd;
    dialog.lpstrFile = path;
    dialog.nMaxFile = (DWORD)(sizeof(path)/sizeof(path[0]));
    dialog.lpstrFilter = L"Media Files\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.apng;*.webp;*.mp4;*.wmv;*.avi;*.mov;*.mkv;*.mpeg;*.mpg;*.m4v;*.webm\0All Files\0*.*\0";
    dialog.Flags = OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST;
    return GetOpenFileNameW(&dialog) ? std::wstring(path) : L"";
}

void handleWebMessage(const std::wstring& message){
    if(message == L"browse"){
        std::wstring path = chooseMediaFile();
        if(!path.empty() && gwebview){
            std::wstring reply = L"selected|"+path;
            gwebview->PostWebMessageAsString(reply.c_str());
        }
        return;
    }
    std::vector<std::wstring> values;
    if(!parseSaveMessage(message,values)){
        if(gwebview) gwebview->PostWebMessageAsString(L"error|Invalid configuration data.");
        return;
    }
    if(saveSettings(values)){
        if(gwebview) gwebview->PostWebMessageAsString(L"saved");
    }
}

template<class Interface,class Derived>
class RefCountedHandler : public Interface{
protected:
    std::atomic<ULONG> references;
    RefCountedHandler() : references(1){}
public:
    ULONG STDMETHODCALLTYPE AddRef() override{
        return ++references;
    }
    ULONG STDMETHODCALLTYPE Release() override{
        ULONG remaining = --references;
        if(!remaining) delete static_cast<Derived*>(this);
        return remaining;
    }
};

class WebMessageHandler : public RefCountedHandler<ICoreWebView2WebMessageReceivedEventHandler,WebMessageHandler>{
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
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender,ICoreWebView2WebMessageReceivedEventArgs* args) override{
        (void)sender;
        LPWSTR value = NULL;
        HRESULT hr = args->TryGetWebMessageAsString(&value);
        if(SUCCEEDED(hr) && value){
            handleWebMessage(value);
            CoTaskMemFree(value);
        }else{
            if(value) CoTaskMemFree(value);
            if(gwebview) gwebview->PostWebMessageAsString(L"error|Unable to read the settings message.");
        }
        return S_OK;
    }
};

class NavigationHandler : public RefCountedHandler<ICoreWebView2NavigationCompletedEventHandler,NavigationHandler>{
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
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender,ICoreWebView2NavigationCompletedEventArgs* args) override{
        (void)sender;
        BOOL success = FALSE;
        if(SUCCEEDED(args->get_IsSuccess(&success)) && !success){
            reportError(L"The settings page could not be loaded.");
            return S_OK;
        }
        sendSettings();
        return S_OK;
    }
};

class ControllerHandler : public RefCountedHandler<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,ControllerHandler>{
    HWND window;
public:
    explicit ControllerHandler(HWND hwnd) : window(hwnd){}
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
            reportError(L"Unable to create the WebView2 controller.");
            return S_OK;
        }
        gcontroller = controller;
        gcontroller->AddRef();
        RECT bounds = {};
        GetClientRect(window,&bounds);
        HRESULT hr = gcontroller->put_Bounds(bounds);
        if(SUCCEEDED(hr)) hr = gcontroller->put_IsVisible(TRUE);
        if(SUCCEEDED(hr)) hr = gcontroller->get_CoreWebView2(&gwebview);
        if(FAILED(hr) || !gwebview){
            reportError(L"Unable to initialize the WebView2 page.");
            return S_OK;
        }

        WebMessageHandler* messageHandler = new WebMessageHandler();
        hr = gwebview->add_WebMessageReceived(messageHandler,&gmessageToken);
        messageHandler->Release();
        if(FAILED(hr)){
            reportError(L"Unable to connect the settings page to the configuration tool.");
            return S_OK;
        }
        NavigationHandler* navigationHandler = new NavigationHandler();
        hr = gwebview->add_NavigationCompleted(navigationHandler,&gnavigationToken);
        navigationHandler->Release();
        if(FAILED(hr)){
            reportError(L"Unable to register the settings page load event.");
            return S_OK;
        }

        ICoreWebView2_3* webview3 = NULL;
        hr = gwebview->QueryInterface(IID_ICoreWebView2_3,(void**)&webview3);
        if(FAILED(hr) || !webview3){
            reportError(L"This WebView2 Runtime is too old to load local configuration assets.");
            return S_OK;
        }
        std::wstring appFolder = exedir();
        hr = webview3->SetVirtualHostNameToFolderMapping(
            L"lockscreen.local",appFolder.c_str(),COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY_CORS);
        webview3->Release();
        if(FAILED(hr)){
            reportError(L"Unable to map the local configuration assets into WebView2.");
            return S_OK;
        }
        hr = gwebview->Navigate(L"https://lockscreen.local/config.html");
        if(FAILED(hr)) reportError(L"Unable to display the WebView2 settings page.");
        return S_OK;
    }
};

class EnvironmentHandler : public RefCountedHandler<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,EnvironmentHandler>{
    HWND window;
public:
    explicit EnvironmentHandler(HWND hwnd) : window(hwnd){}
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
            reportError(L"Microsoft Edge WebView2 Runtime is required. Install or repair the Evergreen WebView2 Runtime and try again.");
            return S_OK;
        }
        genvironment = environment;
        genvironment->AddRef();
        ControllerHandler* controllerHandler = new ControllerHandler(window);
        HRESULT hr = genvironment->CreateCoreWebView2Controller(window,controllerHandler);
        controllerHandler->Release();
        if(FAILED(hr)) reportError(L"Unable to request a WebView2 controller.");
        return S_OK;
    }
};

bool startWebView(HWND window){
    std::wstring pagePath = exedir()+L"config.html";
    std::wstring componentPath = exedir()+L"vendor\\material-web.js";
    std::wstring googleFontPath = exedir()+L"GoogleSans-v14.000\\build\\GoogleSans\\variable\\GoogleSans[GRAD,opsz,wght].ttf";
    std::wstring sourceHanFontPath = exedir()+L"assets\\fonts\\SourceHanSansSC-Regular.otf";
    if(!PathFileExistsW(pagePath.c_str()) || !PathFileExistsW(componentPath.c_str()) ||
       !PathFileExistsW(googleFontPath.c_str()) || !PathFileExistsW(sourceHanFontPath.c_str())){
        reportError(L"Configuration page assets or fonts are missing. Keep config.html, vendor\\material-web.js, assets\\fonts, and GoogleSans-v14.000 beside config_tool.exe.");
        return false;
    }
    std::wstring loaderPath = exedir()+L"WebView2Loader.dll";
    gloader = LoadLibraryW(loaderPath.c_str());
    if(!gloader){
        reportError(L"WebView2Loader.dll is missing. Keep it in the same folder as config_tool.exe.");
        return false;
    }
    CreateEnvironmentFn createEnvironment = (CreateEnvironmentFn)GetProcAddress(gloader,"CreateCoreWebView2EnvironmentWithOptions");
    if(!createEnvironment){
        reportError(L"WebView2Loader.dll does not export the required environment API.");
        return false;
    }
    wchar_t localAppData[MAX_PATH] = {};
    DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA",localAppData,MAX_PATH);
    if(!length || length >= MAX_PATH){
        reportError(L"Unable to determine the local application data folder.");
        return false;
    }
    std::wstring userData = std::wstring(localAppData)+L"\\LockScreenConfigurator\\WebView2Data";
    int createResult = SHCreateDirectoryExW(window,userData.c_str(),NULL);
    if(createResult != ERROR_SUCCESS && createResult != ERROR_ALREADY_EXISTS && createResult != ERROR_FILE_EXISTS){
        reportError(L"Unable to create the WebView2 user data folder.");
        return false;
    }
    EnvironmentHandler* handler = new EnvironmentHandler(window);
    HRESULT hr = createEnvironment(NULL,userData.c_str(),NULL,handler);
    handler->Release();
    if(FAILED(hr)){
        reportError(L"Unable to start Microsoft Edge WebView2 Runtime.");
        return false;
    }
    return true;
}

void closeWebView(){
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

LRESULT CALLBACK windowProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam){
    switch(message){
    case WM_CREATE:
        gini = exedir()+L"lockscreen.ini";
        startWebView(window);
        return 0;
    case WM_SIZE:
        if(gcontroller){
            RECT bounds = {};
            GetClientRect(window,&bounds);
            gcontroller->put_Bounds(bounds);
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:{
        PAINTSTRUCT paint = {};
        HDC dc = BeginPaint(window,&paint);
        RECT client = {};
        GetClientRect(window,&client);
        HBRUSH background = CreateSolidBrush(RGB(243,240,247));
        FillRect(dc,&client,background);
        DeleteObject(background);
        EndPaint(window,&paint);
        return 0;
    }
    case WM_DESTROY:
        closeWebView();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window,message,wParam,lParam);
}

int WINAPI WinMain(HINSTANCE instance,HINSTANCE,LPSTR,int showCommand){
    ginst = instance;
    HRESULT comResult = CoInitializeEx(NULL,COINIT_APARTMENTTHREADED);
    if(FAILED(comResult)){
        MessageBoxW(NULL,L"Unable to initialize Windows components.",L"Configuration Error",MB_OK|MB_ICONERROR);
        return 1;
    }
    WNDCLASSW windowClass = {};
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = instance;
    windowClass.lpszClassName = L"LockScreenWebConfigurator";
    windowClass.hCursor = LoadCursorW(NULL,IDC_ARROW);
    windowClass.hbrBackground = CreateSolidBrush(RGB(243,240,247));
    if(!windowClass.hbrBackground || !RegisterClassW(&windowClass)){
        if(windowClass.hbrBackground) DeleteObject(windowClass.hbrBackground);
        CoUninitialize();
        MessageBoxW(NULL,L"Unable to register the configuration window.",L"Configuration Error",MB_OK|MB_ICONERROR);
        return 1;
    }
    gwnd = CreateWindowExW(0,windowClass.lpszClassName,L"Lock Screen Settings",
        WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,1100,820,
        NULL,NULL,instance,NULL);
    if(!gwnd){
        UnregisterClassW(windowClass.lpszClassName,instance);
        DeleteObject(windowClass.hbrBackground);
        CoUninitialize();
        MessageBoxW(NULL,L"Unable to create the configuration window.",L"Configuration Error",MB_OK|MB_ICONERROR);
        return 1;
    }
    ShowWindow(gwnd,showCommand);
    UpdateWindow(gwnd);
    MSG message;
    int result;
    while((result = GetMessageW(&message,NULL,0,0)) > 0){
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if(result == -1) MessageBoxW(gwnd,L"The configuration message loop failed.",L"Configuration Error",MB_OK|MB_ICONERROR);
    if(IsWindow(gwnd)) DestroyWindow(gwnd);
    UnregisterClassW(windowClass.lpszClassName,instance);
    DeleteObject(windowClass.hbrBackground);
    CoUninitialize();
    return result == -1 ? 1 : 0;
}