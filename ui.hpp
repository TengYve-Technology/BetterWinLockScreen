#ifndef UI_HPP
#define UI_HPP

#include<windows.h>
#include<string>
#include<vector>
#include<cmath>
#include<functional>
#include<shlwapi.h>

#ifndef GET_X_LPARAM
#define GET_X_LPARAM(lp) ((int)(short)LOWORD(lp))
#endif
#ifndef GET_Y_LPARAM
#define GET_Y_LPARAM(lp) ((int)(short)HIWORD(lp))
#endif

inline double ease(double t){
    if(t <= 0) return 0;
    if(t >= 1) return 1;
    double c = 1.70158;
    double u = t-1;
    return 1+(c+1)*u*u*u+c*u*u;
}

inline double easef(double t){
    if(t <= 0) return 0;
    if(t >= 1) return 1;
    return t*(2-t);
}

inline std::wstring exedir(){
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(NULL,p,MAX_PATH);
    PathRemoveFileSpecW(p);
    return std::wstring(p)+L"\\";
}

struct ctrl{
    RECT rc;
    bool hov = false;
    bool foc = false;
    bool lightTheme = false;
    bool primary = false;
    COLORREF foreground = RGB(255,255,255);
    COLORREF primaryColor = RGB(103,80,164);
    COLORREF surfaceColor = RGB(255,255,255);
    COLORREF onSurfaceColor = RGB(29,27,32);
    COLORREF outlineColor = RGB(202,196,208);
    virtual void draw(HDC hdc) = 0;
    virtual LRESULT msg(HWND hw,UINT m,WPARAM w,LPARAM l){ return 0; }
    virtual ~ctrl(){}
};

struct btn : public ctrl{
    std::wstring txt;
    std::wstring fnt;
    std::function<void()> cb;
    bool prs = false;

    btn(int x,int y,int w,int h,const std::wstring& t,std::function<void()> c = nullptr,const std::wstring& f = L"Segoe UI") : txt(t),fnt(f),cb(c){ rc = {x,y,x+w,y+h}; }

    void draw(HDC hdc) override{
        COLORREF bg;
        COLORREF border;
        COLORREF text;
        if(lightTheme){
            if(primary){
                bg = prs
                    ? RGB(GetRValue(primaryColor)*4/5,GetGValue(primaryColor)*4/5,GetBValue(primaryColor)*4/5)
                    : primaryColor;
                border = bg;
                text = foreground;
            }
			else{
                bg = prs ? RGB(234,221,255) : (hov ? RGB(246,242,250) : surfaceColor);
                border = outlineColor;
                text = primaryColor;
            }
        }
		else{
            bg = prs ? RGB(30,30,30) : (hov ? RGB(60,60,60) : RGB(40,40,40));
            border = RGB(80,80,80);
            text = RGB(255,255,255);
        }
        HBRUSH br = CreateSolidBrush(bg);
        HPEN pn = CreatePen(PS_SOLID,1,border);
        HPEN op = (HPEN)SelectObject(hdc,pn);
        HBRUSH ob = (HBRUSH)SelectObject(hdc,br);
        RoundRect(hdc,rc.left,rc.top,rc.right,rc.bottom,12,12);
        SelectObject(hdc,ob);
        SelectObject(hdc,op);
        DeleteObject(br);
        DeleteObject(pn);
        HFONT fn = CreateFontW(-14,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,OUT_TT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH|FF_DONTCARE,fnt.c_str());
        HFONT of = (HFONT)SelectObject(hdc,fn);
        SetTextColor(hdc,text);
        SetBkMode(hdc,TRANSPARENT);
        SIZE sz;
        GetTextExtentPoint32W(hdc,txt.c_str(),(int)txt.length(),&sz);
        TextOutW(hdc,rc.left+(rc.right-rc.left-sz.cx)/2,rc.top+(rc.bottom-rc.top-sz.cy)/2,txt.c_str(),(int)txt.length());
        SelectObject(hdc,of);
        DeleteObject(fn);
    }

    LRESULT msg(HWND hw,UINT m,WPARAM w,LPARAM l) override{
        POINT pt = {GET_X_LPARAM(l),GET_Y_LPARAM(l)};
        if(m == WM_MOUSEMOVE){
            bool was = hov;
            hov = PtInRect(&rc,pt);
            if(hov != was) InvalidateRect(hw,&rc,FALSE);
        }
		else if(m == WM_LBUTTONDOWN){
            hov = PtInRect(&rc,pt);
            if(!hov) return 0;
            prs = true;
            InvalidateRect(hw,&rc,FALSE);
        }
		else if(m == WM_LBUTTONUP && prs){
            prs = false;
            hov = PtInRect(&rc,pt);
            if(hov && cb) cb();
            InvalidateRect(hw,&rc,FALSE);
        }
        return 0;
    }
};

struct edit : public ctrl{
    std::wstring txt;
    bool pwd = false;
    int pos = 0;
    bool blk = true;
    DWORD tm = 0;
    COLORREF bdc = RGB(0,120,215);

    edit(int x,int y,int w,int h,bool p = false){
        rc = {x,y,x+w,y+h};
        pwd = p;
    }

    void draw(HDC hdc) override{
        COLORREF fill = lightTheme ? surfaceColor : RGB(25,25,25);
        COLORREF outline = lightTheme ? (foc ? primaryColor : outlineColor) : (foc ? bdc : RGB(50,50,50));
        HBRUSH br = CreateSolidBrush(fill);
        HPEN pn = CreatePen(PS_SOLID,foc ? 2 : 1,outline);
        HPEN op = (HPEN)SelectObject(hdc,pn);
        HBRUSH ob = (HBRUSH)SelectObject(hdc,br);
        RoundRect(hdc,rc.left,rc.top,rc.right,rc.bottom,10,10);
        SelectObject(hdc,ob);
        SelectObject(hdc,op);
        DeleteObject(br);
        DeleteObject(pn);
        HFONT fn = CreateFontW(-14,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,OUT_TT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH|FF_DONTCARE,L"Segoe UI");
        HFONT of = (HFONT)SelectObject(hdc,fn);
        SetTextColor(hdc,lightTheme ? onSurfaceColor : foreground);
        SetBkMode(hdc,TRANSPARENT);
        std::wstring ds = pwd ? std::wstring(txt.length(),L'*') : txt;
        if(pos > (int)ds.length()) pos = (int)ds.length();
        TextOutW(hdc,rc.left+8,rc.top+6,ds.c_str(),(int)ds.length());
        if(foc){
            if(GetTickCount()-tm > 500){
                blk = !blk;
                tm = GetTickCount();
            }
            if(blk){
                SIZE sz;
                std::wstring sb = ds.substr(0,pos);
                GetTextExtentPoint32W(hdc,sb.c_str(),(int)sb.length(),&sz);
                HPEN cp = CreatePen(PS_SOLID,1,lightTheme ? primaryColor : foreground);
                HPEN op2 = (HPEN)SelectObject(hdc,cp);
                MoveToEx(hdc,rc.left+8+sz.cx,rc.top+6,NULL);
                LineTo(hdc,rc.left+8+sz.cx,rc.bottom-6);
                SelectObject(hdc,op2);
                DeleteObject(cp);
            }
        }
        SelectObject(hdc,of);
        DeleteObject(fn);
    }

    LRESULT msg(HWND hw,UINT m,WPARAM w,LPARAM l) override{
        if(m == WM_LBUTTONDOWN){
            POINT pt = {GET_X_LPARAM(l),GET_Y_LPARAM(l)};
            foc = PtInRect(&rc,pt);
            if(foc){
                SetFocus(hw);
                pos = (int)txt.length();
                blk = true;
                tm = GetTickCount();
            }
            InvalidateRect(hw,&rc,FALSE);
        }
		else if(m == WM_CHAR && foc){
            if(w == VK_BACK){
                if(!txt.empty()){
                    txt.pop_back();
                    if(pos > 0) pos--;
                }
            }
		else if(w >= 32){
                txt += (wchar_t)w;
                pos++;
            }
            InvalidateRect(hw,&rc,FALSE);
        }
        return 0;
    }
};

struct chk : public ctrl{
    std::wstring txt;
    bool on = false;

    chk(int x,int y,const std::wstring& t,bool c = false) : txt(t),on(c){ rc = {x,y,x+200,y+25}; }

    void draw(HDC hdc) override{
        RECT bx = {rc.left,rc.top+2,rc.left+20,rc.top+22};
        HBRUSH b = CreateSolidBrush(on ? RGB(103,80,164) : (lightTheme ? RGB(255,255,255) : RGB(30,30,30)));
        FillRect(hdc,&bx,b);
        DeleteObject(b);
        HPEN p = CreatePen(PS_SOLID,1,lightTheme ? RGB(121,116,126) : RGB(80,80,80));
        HPEN op = (HPEN)SelectObject(hdc,p);
        HBRUSH ob = (HBRUSH)SelectObject(hdc,GetStockObject(NULL_BRUSH));
        Rectangle(hdc,bx.left,bx.top,bx.right,bx.bottom);
        SelectObject(hdc,ob);
        SelectObject(hdc,op);
        DeleteObject(p);
        if(on){
            HPEN ck = CreatePen(PS_SOLID,2,RGB(255,255,255));
            HPEN op2 = (HPEN)SelectObject(hdc,ck);
            MoveToEx(hdc,bx.left+4,bx.top+10,NULL);
            LineTo(hdc,bx.left+8,bx.top+16);
            LineTo(hdc,bx.left+16,bx.top+4);
            SelectObject(hdc,op2);
            DeleteObject(ck);
        }
        HFONT f = CreateFontW(-14,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,OUT_TT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH|FF_DONTCARE,L"Segoe UI");
        HFONT of = (HFONT)SelectObject(hdc,f);
        SetTextColor(hdc,lightTheme ? RGB(29,27,32) : foreground);
        SetBkMode(hdc,TRANSPARENT);
        TextOutW(hdc,rc.left+30,rc.top,txt.c_str(),(int)txt.length());
        SelectObject(hdc,of);
        DeleteObject(f);
    }

    LRESULT msg(HWND hw,UINT m,WPARAM w,LPARAM l) override{
        if(m == WM_LBUTTONDOWN){
            POINT pt = {GET_X_LPARAM(l),GET_Y_LPARAM(l)};
            if(PtInRect(&rc,pt)){
                on = !on;
                InvalidateRect(hw,&rc,FALSE);
            }
        }
        return 0;
    }
};

#endif