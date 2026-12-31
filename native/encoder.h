#pragma once
#include "base.h"
#include <d3d11.h>
#include "vendor/nvEncodeAPI.h"

namespace fc {
ComPtr<ID3D11Device> makeGPU(bool video=false);
class Movie;
struct Click { float x{},y{},radius{},opacity{}; };
class Encoder {
    HMODULE dll{};
    NV_ENCODE_API_FUNCTION_LIST fn{};
    void* session{};
    struct Slot {
        ComPtr<ID3D11Texture2D> nv12;
        ComPtr<ID3D11RenderTargetView> y,uv;
        NV_ENC_REGISTERED_PTR registered{};
        NV_ENC_INPUT_PTR mapped{};
        NV_ENC_OUTPUT_PTR output{};
        Handle ready;
        bool eventRegistered{};
    };
    static constexpr int depth=4;
    Slot ring[depth];
    int64_t submitted{},written{};
    Bounds area{};
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> yps,uvps,smallps;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11Buffer> params;
    ComPtr<ID3D11Texture2D> readable,thumbTex;
    ComPtr<ID3D11RenderTargetView> smallTarget;
    ComPtr<ID3D11Texture2D> copy;
    ComPtr<ID3D11ShaderResourceView> source;
    ComPtr<ID3D11Texture2D> cached;
    void nv(NVENCSTATUS status,const wchar_t* step);
    void initShaders();
    void initSlot(Slot&);
    void convert(ID3D11Texture2D*, Slot&, Click);
    void draw(ID3D11RenderTargetView*,ID3D11PixelShader*,int w,int h);
    void receive(Movie&);
    void submit(Slot&,Movie&);
public:
    ~Encoder();
    std::vector<uint8_t> open(ID3D11Device* gpu,Bounds crop);
    void push(ID3D11Texture2D* tex,Click click,Movie& movie);
    void pushNV12(const BYTE* nv12,Movie& movie);
    void pushSurface(ID3D11Texture2D* nv12,UINT subresource,Movie& movie);
    void finish(Movie& movie);
    std::vector<uint32_t> thumbnail();
};
}
