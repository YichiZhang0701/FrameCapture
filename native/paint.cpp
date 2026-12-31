#include "paint.h"

namespace fc {
using D2D1::ColorF;
Canvas::Canvas() {
    check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,factory.GetAddressOf()),L"无法初始化界面");
    check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(fonts.GetAddressOf())),L"无法加载字体");
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&wic)),L"无法初始化图像库");
    auto props=D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));
    check(factory->CreateDCRenderTarget(&props,&rt),L"无法创建界面画布");
    check(rt->CreateSolidColorBrush(ColorF(ink),&brush),L"无法创建画笔");
    auto res=FindResourceW(nullptr,MAKEINTRESOURCEW(201),RT_RCDATA);
    must(res!=nullptr,L"缺少界面资源");
    auto ptr=static_cast<BYTE*>(LockResource(LoadResource(nullptr,res)));
    ComPtr<IWICStream> stream;
    check(wic->CreateStream(&stream),L"加载图标失败");
    check(stream->InitializeFromMemory(ptr,SizeofResource(nullptr,res)),L"读取图标失败");
    ComPtr<IWICBitmapDecoder> decoder;
    check(wic->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnLoad,&decoder),L"解析图标失败");
    art=decode(decoder.Get());
}
ComPtr<ID2D1Bitmap> Canvas::decode(IWICBitmapDecoder* decoder) {
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    ComPtr<ID2D1Bitmap> out;
    check(decoder->GetFrame(0,&frame),L"无法读取图像");
    check(wic->CreateFormatConverter(&converter),L"无法转换图像");
    check(converter->Initialize(frame.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,
                                0,WICBitmapPaletteTypeCustom),L"图像格式无效");
    D2D1_BITMAP_PROPERTIES p=D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
        D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
    ComPtr<IWICBitmap> detached;
    check(wic->CreateBitmapFromSource(converter.Get(),WICBitmapCacheOnLoad,&detached),L"缓存图像失败");
    check(rt->CreateBitmapFromWicBitmap(detached.Get(),p,&out),L"载入图像失败");
    return out;
}
Canvas::~Canvas(){freeSurface();}
void Canvas::freeSurface() {
    if(mem) {
        SelectObject(mem,old);DeleteDC(mem);mem=nullptr;
    }
    if(dib){DeleteObject(dib);dib=nullptr;}
}
void Canvas::begin(int w,int h,float scale,const RECT* dirty) {
    if(width!=w || height!=h || !mem) {
        freeSurface();
        width=w;height=h;
        BITMAPINFO info{};
        auto& b=info.bmiHeader;
        b.biSize=sizeof(b);b.biWidth=w;b.biHeight=-h;b.biPlanes=1;b.biBitCount=32;b.biCompression=BI_RGB;
        mem=CreateCompatibleDC(nullptr);
        dib=CreateDIBSection(mem,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
        must(dib!=nullptr,L"无法创建窗口位图");
        old=SelectObject(mem,dib);
        RECT r{0,0,w,h};
        check(rt->BindDC(mem,&r),L"无法创建界面缓冲");
    }
    rt->SetDpi(96*scale,96*scale);
    rt->BeginDraw();
    partial=dirty&&(dirty->left||dirty->top||dirty->right<w||dirty->bottom<h);
    if(partial)rt->PushAxisAlignedClip({dirty->left/scale,dirty->top/scale,
        dirty->right/scale,dirty->bottom/scale},D2D1_ANTIALIAS_MODE_ALIASED);
    rt->Clear({0,0,0,0});
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
}
void Canvas::end() {
    if(partial)rt->PopAxisAlignedClip();
    check(rt->EndDraw(),L"界面绘制失败");
}
void Canvas::blit(HDC dc,int x,int y) {BitBlt(dc,x,y,width,height,mem,0,0,SRCCOPY);}
void Canvas::layer(HWND window) {
    RECT r{};GetWindowRect(window,&r);
    POINT pt{r.left,r.top},origin{};
    SIZE size{width,height};
    BLENDFUNCTION alpha{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
    must(UpdateLayeredWindow(window,nullptr,&pt,&size,mem,&origin,0,&alpha,ULW_ALPHA),L"无法显示选区");
}
void Canvas::snapshot(const fs::path& path){savePixels(wic.Get(),path,width,height,pixels,false);}
ComPtr<ID2D1Bitmap> Canvas::pixelsBitmap(int w,int h,const std::vector<uint32_t>& data) {
    if(w<=0||h<=0||data.size()!=size_t(w)*h)return {};
    ComPtr<ID2D1Bitmap> image;
    auto props=D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
        D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
    check(rt->CreateBitmap({UINT32(w),UINT32(h)},data.data(),UINT32(w)*4,props,&image),L"载入预览失败");
    return image;
}
void Canvas::bitmap(ID2D1Bitmap* image,Box box,float radius) {
    if(!image)return;
    ComPtr<ID2D1RoundedRectangleGeometry> mask;
    if(radius>0&&SUCCEEDED(factory->CreateRoundedRectangleGeometry({box.rect(),radius,radius},&mask))) {
        auto layer=D2D1::LayerParameters(box.rect(),mask.Get());
        rt->PushLayer(&layer,nullptr);
    }
    rt->DrawBitmap(image,box.rect(),1,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    if(mask)rt->PopLayer();
}
ID2D1SolidColorBrush* Canvas::tint(unsigned color,float opacity) {
    brush->SetColor(ColorF(color,opacity));return brush.Get();
}
void Canvas::fill(Box b,unsigned col,float alpha,float r) {
    if(b.w<=0 || b.h<=0)return;
    if(r>0)rt->FillRoundedRectangle({b.rect(),r,r},tint(col,alpha));
    else rt->FillRectangle(b.rect(),tint(col,alpha));
}
void Canvas::stroke(Box b,unsigned col,float alpha,float r,float thickness) {
    rt->DrawRoundedRectangle({b.rect(),r,r},tint(col,alpha),thickness);
}
void Canvas::line(float x1,float y1,float x2,float y2,unsigned col,float alpha,float thickness) {
    rt->DrawLine({x1,y1},{x2,y2},tint(col,alpha),thickness);
}
void Canvas::dot(float x,float y,float radius,unsigned col,float alpha) {
    rt->FillEllipse({{x,y},radius,radius},tint(col,alpha));
}
void Canvas::ring(float x,float y,float radius,unsigned col,float thick,float alpha) {
    rt->DrawEllipse({{x,y},radius,radius},tint(col,alpha),thick);
}
void Canvas::gradient(Box b,float r,std::initializer_list<std::pair<float,unsigned>> stops,bool side,float opacity) {
    std::vector<D2D1_GRADIENT_STOP> map;
    for(auto [pos,col]:stops)map.push_back({pos,ColorF(col,opacity)});
    ComPtr<ID2D1GradientStopCollection> list;
    ComPtr<ID2D1LinearGradientBrush> g;
    check(rt->CreateGradientStopCollection(map.data(),UINT32(map.size()),&list),L"创建渐变失败");
    check(rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({b.x,b.y},
        side?D2D1_POINT_2F{b.x+b.w,b.y}:D2D1_POINT_2F{b.x,b.y+b.h}),list.Get(),&g),L"创建渐变画笔失败");
    rt->FillRoundedRectangle({b.rect(),r,r},g.Get());
}
float Canvas::text(const wstring& s,Box b,float size,unsigned col,int weight,int align,bool english,float alpha) {
    if(s.empty() || b.w<=0)return 0;
    auto& fmt=formats[{int(size*10),weight,english}];
    if(!fmt) {
        check(fonts->CreateTextFormat(english?L"Segoe UI":L"Microsoft YaHei UI",nullptr,
            static_cast<DWRITE_FONT_WEIGHT>(weight),DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,size,
            L"zh-CN",&fmt),L"初始化字体失败");
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};
        ComPtr<IDWriteInlineObject> ellipsis;
        fonts->CreateEllipsisTrimmingSign(fmt.Get(),&ellipsis);
        fmt->SetTrimming(&trim,ellipsis.Get());
    }
    fmt->SetTextAlignment(align==1?DWRITE_TEXT_ALIGNMENT_CENTER:align==2?DWRITE_TEXT_ALIGNMENT_TRAILING:DWRITE_TEXT_ALIGNMENT_LEADING);
    ComPtr<IDWriteTextLayout> layout;
    if(FAILED(fonts->CreateTextLayout(s.c_str(),UINT32(s.size()),fmt.Get(),b.w,b.h,&layout)))return 0;
    DWRITE_TEXT_METRICS metrics{};layout->GetMetrics(&metrics);
    if(alpha>0)rt->DrawTextLayout({b.x,b.y},layout.Get(),tint(col,alpha),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    return metrics.width;
}
void Canvas::sprite(Box target,Box source,float opacity) {
    auto src=source.rect();
    rt->DrawBitmap(art.Get(),target.rect(),opacity,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,&src);
}
void Canvas::icon(Glyph glyph,float x,float y,float size,int variant,float alpha) {
    sprite({x-size/2,y-size/2,size,size},{float(glyph)*54.f,264.f+variant*54,54,54},alpha);
}
void Canvas::toggle(float x,float y,bool on) {
    fill({x,y,35,21},on?blue:0xb5b8c0,1,10.5f);
    float center=x+(on?24.5f:10.5f);
    dot(center,y+11.4f,9,0x0d1639,.1f);
    dot(center,y+10.5f,8.7f,white);
}
ID2D1Bitmap* Canvas::cachedThumbnail(uint64_t id)const {
    auto it=thumbs.find(id);
    return it==thumbs.end()?nullptr:it->second.bitmap.Get();
}
bool Canvas::thumb(const Library& lib,const Take& take,Box b) {
    if(!thumbs.contains(take.id)&&thumbs.size()>=24) {
        auto oldest=std::min_element(thumbs.begin(),thumbs.end(),
            [](auto& a,auto& c){return a.second.lastUse<c.second.lastUse;});
        thumbs.erase(oldest);
    }
    auto& entry=thumbs[take.id];
    if(!entry.lastUse) {
        ComPtr<IWICBitmapDecoder> decoder;
        if(SUCCEEDED(wic->CreateDecoderFromFilename(lib.thumbnail(take.id).c_str(),nullptr,GENERIC_READ,
            WICDecodeMetadataCacheOnLoad,&decoder))) {
            try{entry.bitmap=decode(decoder.Get());}catch(const Failure&){}
        }
    }
    entry.lastUse=++use;
    if(!entry.bitmap)return false;
    ComPtr<ID2D1RoundedRectangleGeometry> clip;
    factory->CreateRoundedRectangleGeometry({b.rect(),6,6},&clip);
    auto layer=D2D1::LayerParameters(b.rect(),clip.Get());
    rt->PushLayer(&layer,nullptr);
    rt->DrawBitmap(entry.bitmap.Get(),b.rect(),1,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    rt->PopLayer();
    return true;
}


static void trash(Canvas& c,float x,float y,unsigned color) {
    float w=1.32f;
    c.stroke({x-4.7f,y-3.4f,9.4f,10.1f},color,1,1.6f,w);
    c.line(x-6.8f,y-3.6f,x+6.8f,y-3.6f,color,1,w);
    c.stroke({x-2.35f,y-6.3f,4.7f,2.7f},color,1,1.1f,w);
    for(float dx:{-1.55f,1.55f})c.line(x+dx,y-1.2f,x+dx,y+4.4f,color,1,1.13f);
}

static void popup(Canvas& c,Box r,float radius) {
    for(int i=14;i>0;--i) {
        Box shadow=r.inset(-i*.8f);shadow.y+=4;
        c.fill(shadow,0x182136,.011f,radius+i*.8f);
    }
    c.fill(r,white,1,radius);
    c.stroke(r.inset(.5f),0x1f3052,.09f,radius-.5f);
}
void View::displayMenu(Canvas& c,const Library& lib) {
    using A=Action;
    buttons.clear();
    add({0,0,float(width),float(height)},A::Dismiss);
    int count=visibleDisplays();
    Box menuBox{20,166,325,14.f+count*53};
    popup(c,menuBox,17);
    for(int row=0;row<count;++row) {
        int i=row+menuFirst;
        const auto& d=displays.at(i);
        Box item{27,173+53.f*row,311,53};
        float mid=item.y+26.5f;
        bool checked=i==fullIndex && !lib.config.region;
        bool highlight=i==menuCursor;
        add(item,A::Monitor,{},i);
        if(highlight)c.fill(item,0xe9f3ff,1,11);
        unsigned accent=checked||highlight?blue:gray;
        c.stroke({41.75f,mid-9.75f,26.5f,17.5f},accent,1,3.25f,1.45f);
        c.line(48,mid+11,62,mid+11,accent,1,1.4f);
        c.text(std::to_wstring(d.number),{41,mid-10.5f,28,18.5f},11.5f,accent,650,1,true);
        wstring title=d.name.empty()?d.label():d.name;
        c.text(title,{82,mid-22,215,24},13.5f,ink,600,0,true);
        wstring position;
        if(d.primary)position=L"   ·   主显示器";
        else if(d.bounds.x+d.bounds.w<=0)position=L"   ·   左侧";
        else if(d.bounds.y+d.bounds.h<=0)position=L"   ·   上方";
        else {
            auto primary=findDisplay(displays,{});
            if(primary>=0)position=d.bounds.y>=displays[primary].bounds.h?L"   ·   下方":L"   ·   右侧";
        }
        c.text(dimensions(d.bounds.w,d.bounds.h)+position,
               {82,mid+1,225,21},11.5f,gray);
        if(checked)c.icon(Check,315,mid,18,1);
    }
    if(count<int(displays.size())) {
        float h=menuBox.h-25.f;
        c.fill({338,178+h*menuFirst/displays.size(),3,h*count/displays.size()},ink,.22f,1.5f);
    }
}
void View::deleteDialog(Canvas& c) {
    using A=Action;
    buttons.clear();
    add({0,0,float(width),float(height)},A::Dismiss);
    c.fill({0,0,float(width),float(height)},0x121b35,.22f,28);
    float top=std::round((height-204)*.5f);
    Box panel{91,top,392,204};
    popup(c,panel,23);
    add(panel,A::None);
    c.dot(131,top+40,17,0xffebe9);
    trash(c,131,top+40,0xe43b32);
    c.text(pending.missing?L"从列表移除这条录像？":L"将录像移入回收站？",
           {159,top+18,305,42},16,ink,650);
    c.text(pending.path.filename().wstring(),{115,top+65,344,24},14,ink,600,0,true);
    c.text(pending.path.parent_path().wstring(),{115,top+89,344,21},12,gray,400,0,true);
    c.text(pending.missing?L"原文件已不在此位置，只移除列表记录。":L"可以在 Windows 回收站中还原此文件。",
           {115,top+113,344,22},12.5f,gray);
    Box cancel{269,top+149,88,35},confirm{367,top+149,92,35};
    add(cancel,A::Cancel);
    add(confirm,A::Confirm);
    c.fill(cancel,hover.is(A::Cancel)?0xe4e6ec:0xeff0f4,1,17.5f);
    c.text(L"取消",cancel,13,ink,600,1);
    c.fill(confirm,hover.is(A::Confirm)?0xe63229:0xf3443a,1,17.5f);
    c.text(pending.missing?L"移除":L"移入回收站",confirm,13,white,600,1);
}

void View::draw(Canvas& c,const Library& lib) {
    buttons.clear();
    Box panel{0,0,float(width),float(height)};
    c.gradient(panel,28,{{0.f,0xeaf4ff},{.25f,0xfff8f7},{.52f,0xfbe5e7},{.75f,0xeee6f3},{1.f,0xc4d5f7}});
    c.gradient(panel,28,{{0.f,0xf4f2fa},{.47f,0xfff6f9},{1.f,0xf7e4ca}},true,.19f);
    mainPage(c,lib);
    if(settings)settingsDialog(c,lib);
    else if(menu)displayMenu(c,lib);
    else if(pending.id)deleteDialog(c);
    for(auto& b:buttons)if(b.action!=Action::None&&focus.is(b.action,b.i))
        c.stroke(b.r.inset(2),b.is(Action::Confirm)?white:blue,.9f,pending.id?15.f:10.f,1.5f);
    c.stroke(panel.inset(.8f),white,.85f,27.5f,1.4f);
    if(!notice.empty() && !pending.id && !menu) {
        float w=std::min(panel.w-28,c.text(notice,{0,0,700,32},13,white,400,0,false,0)+36);
        Box toast{(panel.w-w)*.5f,panel.h-46,w,34};
        c.fill(toast,0x202331,.94f,17);
        c.text(notice,toast.inset(5),13,white,400,1);
    }
}
void View::mainPage(Canvas& c,const Library& lib) {
    using A=Action;
    auto& cfg=current(lib);
    c.sprite({23,19,28,28},{0,0,112,112});
    c.text(L"FrameCapture",{60,16,222,34},16.5f,ink,700,0,true);
    auto winButton=[&](float x,A a,Glyph icon,float size,const wchar_t* hint) {
        add({x-15,17,30,31},a,hint);
        bool hot=hover.is(a);
        if(hot)c.dot(x,32.5f,14,a==A::Close?0xff4340:ink,a==A::Close?.95f:.06f);
        c.icon(icon,x,32.5f,size,hot&&a==A::Close?2:0);
    };
    winButton(461.5f,A::Settings,Gear,19,L"设置");
    c.line(484.5f,24,484.5f,41,ink,.09f);
    winButton(508,A::Min,Minimize,17,L"最小化");
    winButton(540.5f,A::Close,XMark,15,cfg.closeToTray?L"最小化到托盘":busy?L"保存并退出":L"退出");

    for(int i=0;i<2;++i) {
        float x=i?293.f:20.f;
        Box card{x,62,261,99};
        bool chosen=bool(i)==cfg.region;
        auto action=i?A::Area:A::Full;
        if(!busy)add(card,action,i?L"显示选区，再次点击可重新框选":L"选择要录制的显示器");
        c.fill({x,64,261,99},0x303546,.025f,20);
        if(chosen) {
            c.gradient(card,20,{{0.f,0xe7f3ff},{1.f,0xe1edfe}});
            c.stroke(card.inset(1),blue,1,19,1.8f);
            c.dot(x+241.5f,81.5f,8.5f,blue);
            c.icon(Check,x+241.5f,81.5f,14,2);
        } else {
            c.fill(card,white,hover.is(action)?.92f:.74f,20);
            c.stroke(card.inset(.5f),white,.9f,19.5f);
        }
        c.sprite({x+10,70,128,88},{i?512.f:128.f,0,384,264});
        unsigned titleColor=chosen?0x0072f0:ink;
        if(i) {
            c.text(L"框选区域",{x+139,84,111,29},14.5f,titleColor,650);
            c.text(cfg.crop.w?dimensions(cfg.crop.w,cfg.crop.h):L"拖动选取",
                   {x+139,111,113,21},12,gray,400,0,cfg.crop.w!=0);
        } else {
            const auto* d=fullIndex>=0?&displays.at(fullIndex):nullptr;
            c.text(L"全屏",{x+139,84,43,29},14.5f,titleColor,650);
            Box chip{x+178,88,44,22};
            c.fill(chip,titleColor,hover.is(A::Full)||menu?.13f:.073f,7);
            c.text(d?std::to_wstring(d->number):L"–",{chip.x+2,87,23,23},13,titleColor,650,1,true);
            float y=menu?101.f:97.f,dy=menu?-4.f:4.f;
            c.line(chip.x+26,y,chip.x+30,y+dy,titleColor,.9f,1.5f);
            c.line(chip.x+30,y+dy,chip.x+34,y,titleColor,.9f,1.5f);
            c.text(d?dimensions(d->bounds.w,d->bounds.h):L"重新选择显示器",
                   {x+139,111,119,21},12,d?gray:0xc7352d,400,0,d!=nullptr);
        }
    }
    c.fill({20,175,310,47},0x272334,.023f,23.5f);
    c.fill({20,173,310,47},white,.72f,23.5f);
    c.stroke({20.5f,173.5f,309,46},white,.78f,23);
    c.line(175.5f,187,175.5f,206,ink,.09f);
    for(int i=0;i<2;++i) {
        bool on=i?cfg.mic:cfg.loopback;
        auto a=i?A::Mic:A::System;
        float left=i?175.f:20.f;
        if(!busy)add({left,173,155,47},a,i?L"录入默认麦克风":L"录入电脑播放的声音");
        if(hover.is(a))c.fill({left+3,176,149,41},blue,.04f,21);
        c.icon(i?(on?Microphone:MicOff):(on?Volume:Muted),left+23,196,17,on?1:0);
        c.text(i?L"麦克风":L"系统声音",{left+39,176,68,40},13,ink);
        c.toggle(left+106,186,on);
    }
    Box record{342,173,212,47};
    if(!stopping)add(record,A::Record,busy?L"停止并保存":cfg.shortcut.label());
    for(int i=8;i>0;--i)c.fill({342.f-i,176.f-i,212.f+i*2,47.f+i*2},0xf63831,.014f,23.5f+i);
    c.gradient(record,23.5f,{{0.f,busy?0xff4436u:0xff5349u},{1.f,busy?0xe72922u:0xff3330u}});
    c.stroke(record.inset(.5f),white,.25f,23);
    if(hover.is(A::Record))c.fill(record,white,.09f,23.5f);
    if(!busy) {
        c.ring(364,196,7.5f,white,1.35f);
        c.dot(364,196,5.45f,white);
        c.text(L"开始录制",{377,175,69,42},15,white,700);
        auto hotkey=cfg.shortcut.label();
        c.fill({450,185,88,22},white,.21f,6);
        c.text(hotkey,{451,184,86,24},hotkey.size()>12?10.3f:11.6f,white,600,1,true);
    } else if(stopping||elapsed<0) {
        c.text(stopping?L"正在保存…":L"正在启动…",record,14,white,650,1);
    } else {
        c.fill({375,190,12,12},white,1,2);
        c.text(L"录制中",{396,175,60,42},15,white,700);
        c.text(duration(elapsed,true),{457,175,86,42},15,white,650,0,true);
    }

    c.text(L"我的录像",{24,232,95,37},15,ink,650);
    wstring count=std::to_wstring(lib.takes.size());
    float countW=std::max(21.f,12.f+7.f*count.size());
    c.fill({92,241,countW,19},ink,.055f,9.5f);
    c.text(count,{92,240,countW,21},11.5f,gray,600,1,true);
    add({438,231,116,40},A::OpenFolder,L"在资源管理器中打开保存目录");
    if(hover.is(A::OpenFolder))c.fill({444,235,110,31},blue,.06f,14);
    c.icon(Folder,466,250.5f,15,1);
    c.text(L"打开文件夹",{479,231,75,39},13,blue);
    float listH=12.f+rows*63;
    c.fill({20,275,534,listH},0x3d4b79,.025f,18);
    c.fill({20,273,534,listH},white,.735f,18);
    c.stroke({20.5f,273.5f,533,listH-1},white,.66f,17.5f);
    if(lib.takes.empty()) {
        float cy=273+listH/2;
        c.dot(287,cy-31,27,0x83abec,.12f);
        c.icon(LibraryIcon,287,cy-31,25,1,.86f);
        c.text(L"还没有录像",{20,cy+5,534,31},15,ink,600,1);
        c.text(L"录制结束后，视频会自动保存在这里",{20,cy+35,534,24},12.5f,gray,400,1);
    }
    for(int row=0;row<rows && first+row<int(lib.takes.size());row++) {
        int i=first+row;
        auto& take=lib.takes[i];
        Box r{26,279+63.f*row,522,63};
        bool pick=i==selected;
        bool over=!menu&&!pending.id&&hover.i==i;
        add(r,A::Row,take.path.wstring()+L"\n拖出录像文件  ·  Ctrl + C 复制",i);
        if(pick) {
            c.fill(r,0xddeeff,.92f,12);
            c.stroke(r.inset(.5f),0x1486ff,.14f,11.5f);
        } else if(over)c.fill(r,ink,.035f,12);
        Box pic{36,r.y+10,78,44};
        if(!c.thumb(lib,take,pic)) {
            c.fill(pic,0xdde4f2,1,6);
            c.icon(Play,75,pic.y+22,18);
        }
        wstring time=duration(std::max(1,(take.frames+fps/2)/fps));
        float tw=time.size()>5?49.f:34.f;
        c.fill({112-tw,r.y+36,tw,16},0x080b18,.7f,5);
        c.text(time,{112-tw,r.y+35,tw,17},10,white,600,1,true);
        float nameW=c.text(take.path.filename().wstring(),{126,r.y+8,181,27},14,ink,600,0,true);
        if(pick||over) {
            c.icon(Pencil,126+nameW+16,r.y+22,14);
            add({126+nameW+4,r.y+7,25,29},A::Rename,L"重命名  F2",i);
        }
        c.text(when(take.time),{126,r.y+33,202,23},12,gray);
        auto rowButton=[&](float left,Action action,Glyph glyph,const wchar_t* label,const wchar_t* tip) {
            Box p{left,r.y+17,68,30};
            bool hovering=hover.is(action,i);
            add(p,action,tip,i);
            c.fill({p.x,p.y+1,p.w,p.h},0x242738,.044f,15);
            c.fill(p,white,hovering?1:.91f,15);
            if(hovering)c.stroke(p.inset(.5f),blue,.23f,14.5f);
            c.icon(glyph,p.x+19,p.y+15,16,pick||over?1:0);
            c.text(label,{p.x+30,p.y,38,30},12.5f,pick||over?blue:ink);
        };
        rowButton(346,A::Play,Play,L"播放",L"用默认播放器打开");
        rowButton(424,A::Trim,Cut,L"裁切",L"选取需要保留的片段");
        Box bin{500,r.y+15,36,34};
        add(bin,A::Remove,L"删除录像  Delete",i);
        bool hot=hover.is(A::Remove,i);
        c.dot(518,r.y+33,15,0x242738,.045f);
        c.dot(518,r.y+32,15,hot?0xffe9e7:white,.94f);
        trash(c,518,r.y+32,hot?0xe02b24:gray);
    }
    if(int(lib.takes.size())>rows) {
        float h=listH-28,thumbH=std::max(18.f,h*rows/lib.takes.size());
        float top=287+(h-thumbH)*first/(lib.takes.size()-rows);
        c.fill({548,top,3,thumbH},ink,.24f,1.5f);
        add({542,287,12,h},A::Scroll);
    }
    float fy=height-29.5f;
    if(!busy)add({20,fy-17,424,34},A::Directory,L"更换保存目录  "+cfg.folder.wstring());
    if(hover.is(A::Directory))c.fill({19,fy-15,422,30},white,.38f,12);
    c.icon(Folder,33,fy,15,1);
    float pathW=c.text(cfg.folder.wstring(),{49,fy-14,364,28},12,gray,400,0,true);
    c.icon(Right,49+pathW+15,fy,12);
    if(selected>=0) {
        add({468,fy-17,86,34},A::Rename,L"重命名选中的录像",selected);
        c.fill({482,fy-10,25,21},white,.68f,5);
        c.text(L"F2",{482,fy-12,25,24},11,gray,600,1,true);
        c.text(L"重命名",{512,fy-12,42,24},12,gray);
    }
}

void View::settingsDialog(Canvas& c,const Library& lib) {
    using A=Action;
    auto& cfg=lib.config;
    Box host{0,0,float(width),float(height)},panel=settingsBox();
    const float x=panel.x,y=panel.y;
    // Only the sheet and its backdrop receive clicks while it is open.
    buttons.clear();
    add(host,A::Dismiss);
    add(panel,A::None);
    c.fill(host,0x11223e,.21f,28);
    popup(c,panel,24);
    c.gradient(panel,24,{{0.f,0xecf4ff},{.45f,0xfff4f3},{1.f,0xe4eafa}});
    c.gradient(panel,24,{{0.f,white},{1.f,0xffe5d6}},true,.23f);
    c.stroke(panel.inset(.65f),white,.95f,23.5f,1.3f);
    c.icon(Gear,x+35,y+34,20,1);
    c.text(L"设置",{x+54,y+12,200,43},17.5f,ink,650);
    add({x+369,y+12,54,44},A::CloseSettings,L"关闭设置  Esc");
    bool hot=hover.is(A::CloseSettings);
    c.dot(x+399,y+34,14.5f,hot?0xdadfe9:white,hot?.9f:.73f);
    c.icon(XMark,x+399,y+34,14);

    Box hotkey{x+20,y+66,394,80},mouse{x+20,y+158,394,106};
    Box tray{x+20,y+276,394,53};
    for(auto card:{hotkey,mouse,tray}) {
        c.fill({card.x,card.y+1.5f,card.w,card.h},0x2d3c62,.04f,17);
        c.fill(card,white,.82f,17);
        c.stroke(card.inset(.5f),white,.92f,16.5f);
    }
    c.icon(Keyboard,x+45.5f,y+93,19);
    c.text(L"录制快捷键",{x+66,y+69,132,48},14,ink,550);
    auto label=learning?L"请按快捷键":cfg.shortcut.label();
    float w=std::max(106.f,22.f+c.text(label,{0,0,198,28},13.5f,ink,600,1,true,0));
    Box key{x+398-w,y+78,w,30};
    if(!busy)add(key.inset(-4),A::Learn,L"按新的录制快捷键");
    c.fill({key.x,key.y+1.5f,w,key.h},ink,.08f,9);
    c.fill(key,white,1,9);
    c.stroke(key.inset(.5f),learning||hover.is(A::Learn)?blue:0xdfe1e6,1,8.5f,learning?1.6f:1.f);
    c.text(label,key,13.5f,learning?blue:ink,600,1,true);
    bool reset=!learning&&!busy&&cfg.shortcut!=Shortcut{};
    auto hint=busy?L"录制结束后可修改快捷键和鼠标设置":learning?L"按功能键或组合键，Esc 取消":L"按一次开始录制，再按一次停止";
    c.text(learnError.empty()?hint:learnError,{x+66,y+109,reset?238.f:335.f,28},12,
        learnError.empty()?gray:0xc02f29);
    if(reset) {
        add({x+319,y+110,82,29},A::Restore,L"恢复为 "+Shortcut{}.label());
        c.text(L"恢复默认",{x+320,y+109,78,28},12,blue,400,2);
    }
    for(int i=0;i<2;++i) {
        bool enabled=i?cfg.clicks:cfg.cursor;
        auto action=i?A::Clicks:A::Cursor;
        Box box{mouse.x,mouse.y+53*i,mouse.w,53};
        if(!busy)add(box,action);
        if(hover.is(action))c.fill(box.inset(3),blue,.04f,14);
        c.icon(i?Ripple:Mouse,x+45.5f,box.y+26.5f,19,enabled?1:0);
        c.text(i?L"显示鼠标点击效果":L"显示鼠标指针",{x+66,box.y,260,box.h},14);
        c.toggle(x+363,box.y+16,enabled);
    }
    c.line(x+66,y+211,x+398,y+211,ink,.09f);

    add(tray,A::CloseToTray,cfg.closeToTray?L"点主窗口的关闭按钮后，录制和快捷键继续生效":L"点主窗口的关闭按钮后，保存录像并退出");
    if(hover.is(A::CloseToTray))c.fill(tray.inset(3),blue,.04f,14);
    const float cx=x+45.5f,cy=tray.y+26.5f;
    const auto color=cfg.closeToTray?blue:ink;
    c.line(cx,cy-8,cx,cy+2,color,1,1.6f);
    for(int side:{-1,1}) {
        c.line(cx,cy+2,cx+side*4,cy-2,color,1,1.6f);
        c.line(cx+side*7.5f,cy+2,cx+side*7.5f,cy+6.5f,color,1,1.6f);
    }
    c.line(cx-7.5f,cy+6.5f,cx+7.5f,cy+6.5f,color,1,1.6f);
    c.text(L"关闭时最小化到托盘",{x+66,tray.y,275,tray.h},14);
    c.toggle(x+363,tray.y+16,cfg.closeToTray);
}
} // namespace fc
