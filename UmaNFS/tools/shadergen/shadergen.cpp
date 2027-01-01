// shadergen <out.h>: compiles the toon shader's HLSL (render/ToonShaderSource.h) with Microsoft's D3DX into DWORD arrays.
// Run by build.ps1 before the ASI is built.
#include <d3dx9.h>
#include <cstdio>
#include <cstring>
#include "../../render/ToonShaderSource.h"

static bool Emit(FILE* f, const char* name, const char* src, const char* profile) {
    ID3DXBuffer *code = nullptr, *err = nullptr;
    if (FAILED(D3DXCompileShader(src, (UINT)strlen(src), nullptr, nullptr, "main", profile, 0, &code, &err, nullptr))) {
        printf("%s: %s\n", name, err ? (const char*)err->GetBufferPointer() : "compile failed");
        return false;
    }
    const DWORD* d = (const DWORD*)code->GetBufferPointer();
    const DWORD n = code->GetBufferSize() / 4;
    fprintf(f, "static const DWORD %s[] = {", name);
    for (DWORD i = 0; i < n; ++i) fprintf(f, "%s0x%08lX,", i % 10 ? " " : "\n    ", d[i]);
    fprintf(f, "\n};\n");
    printf("%s: %lu bytes\n", name, n * 4);
    code->Release();
    return true;
}

int main(int argc, char** argv) {
    FILE* f = nullptr;
    if (argc != 2 || fopen_s(&f, argv[1], "w")) { printf("shadergen <out.h>\n"); return 2; }
    fprintf(f, "#pragma once\n// made by shadergen from render/ToonShaderSource.h; do not edit\n");
    const bool ok = Emit(f, "kToonVS", render::kVS, "vs_3_0") && Emit(f, "kToonPS", render::kPS, "ps_3_0") &&
                    Emit(f, "kToonOutlinePS", render::kOutlinePS, "ps_3_0");
    fclose(f);
    return ok ? 0 : 1;
}
