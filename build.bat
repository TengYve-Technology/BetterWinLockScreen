g++ -o lock.exe lock.cpp -mwindows -DUNICODE -D_UNICODE -IWebView2\include -lcredui -lcomctl32 -ladvapi32 -lcrypt32 -lgdi32 -lshell32 -lshlwapi -lole32 -loleaut32 -luuid -O2 -std=c++17
g++ -o config_tool.exe config.cpp -mwindows -DUNICODE -D_UNICODE -IWebView2\include -lcrypt32 -lcomctl32 -lshlwapi -lshell32 -lole32 -loleaut32 -luuid -O2 -std=c++17

pause