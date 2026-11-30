/* Compiles one HLSL file to DXBC (a .cso file) with D3DCompileFromFile from the
 * d3dcompiler_47.dll found next to this exe (Microsoft's, not Wine's).
 * Usage: compile.exe <target, for example ps_5_0> <in.hlsl> <out.cso>
 * The flags match RenoDX's CMake rule for *_5_x shaders: /O3 /Gec /DNDEBUG
 * /D__SHADER_TARGET_MAJOR=5 /D__SHADER_TARGET_MINOR=0, entry point main.
 * #include paths resolve relative to the including file. The handler is our own,
 * because the standard one (D3D_COMPILE_STANDARD_FILE_INCLUDE) loses the
 * directory of nested includes under Wine. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
typedef struct Blob Blob;
typedef struct { void *qi, *addref; ULONG(__stdcall *Release)(Blob *); void *(__stdcall *Ptr)(Blob *); SIZE_T(__stdcall *Size)(Blob *); } BlobVtbl;
struct Blob { BlobVtbl *v; };
typedef struct { const char *name, *value; } Macro;
typedef HRESULT(WINAPI *compile_fn)(const WCHAR *, const Macro *, void *, const char *, const char *, UINT, UINT, Blob **, Blob **);

/* ID3DInclude: Open receives the data pointer of the including file (NULL for
 * the top-level file), so each opened file remembers its own directory. */
typedef struct Include Include;
typedef struct {
  HRESULT(__stdcall *Open)(Include *, int type, const char *name, const void *parent, const void **data, UINT *bytes);
  HRESULT(__stdcall *Close)(Include *, const void *data);
} IncludeVtbl;
struct Include { const IncludeVtbl *v; };
enum { MAX_FILES = 256 };
static struct { char *data; char dir[MAX_PATH]; } files[MAX_FILES];
static char top_dir[MAX_PATH];

static void dir_of(const char *path, char *dir) {
  char full[MAX_PATH], *name;
  GetFullPathNameA(path, MAX_PATH, full, &name);
  if (name) *name = 0;
  strcpy(dir, full);
}

static HRESULT __stdcall inc_open(Include *self, int type, const char *name, const void *parent, const void **data, UINT *bytes) {
  (void)self; (void)type;
  const char *base = top_dir;
  for (int i = 0; parent && i < MAX_FILES; i++)
    if (files[i].data == parent) { base = files[i].dir; break; }
  char path[MAX_PATH];
  snprintf(path, sizeof path, "%s%s", base, name);
  FILE *f = fopen(path, "rb");
  if (!f) { fprintf(stderr, "include not found: %s\n", path); return E_FAIL; }
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  char *buf = malloc(n + 1);
  fread(buf, 1, n, f); fclose(f); buf[n] = 0;
  for (int i = 0; i < MAX_FILES; i++)
    if (!files[i].data) { files[i].data = buf; dir_of(path, files[i].dir); break; }
  *data = buf; *bytes = (UINT)n;
  return S_OK;
}

static HRESULT __stdcall inc_close(Include *self, const void *data) {
  (void)self;
  for (int i = 0; i < MAX_FILES; i++)
    if (files[i].data == data) { files[i].data = NULL; break; }
  free((void *)data);
  return S_OK;
}
static const IncludeVtbl include_vtbl = {inc_open, inc_close};
static Include include = {&include_vtbl};
#define OPTIMIZATION_LEVEL3 (1u << 15)
#define BACKWARDS_COMPATIBILITY (1u << 12) /* /Gec */
int main(int argc, char **argv) {
  if (argc != 4) { fprintf(stderr, "usage: compile.exe <target> <in.hlsl> <out.cso>\n"); return 2; }
  HMODULE m = LoadLibraryA("d3dcompiler_47.dll");
  compile_fn c = m ? (compile_fn)GetProcAddress(m, "D3DCompileFromFile") : NULL;
  if (!c) { fprintf(stderr, "no D3DCompileFromFile\n"); return 1; }
  WCHAR in[MAX_PATH];
  MultiByteToWideChar(CP_UTF8, 0, argv[2], -1, in, MAX_PATH);
  dir_of(argv[2], top_dir);
  const Macro defines[] = {{"NDEBUG", "1"}, {"__SHADER_TARGET_MAJOR", "5"}, {"__SHADER_TARGET_MINOR", "0"}, {NULL, NULL}};
  Blob *code = NULL, *errors = NULL;
  HRESULT hr = c(in, defines, &include, "main", argv[1], OPTIMIZATION_LEVEL3 | BACKWARDS_COMPATIBILITY, 0, &code, &errors);
  if (errors) { fwrite(errors->v->Ptr(errors), 1, errors->v->Size(errors), stderr); errors->v->Release(errors); }
  if (FAILED(hr)) { fprintf(stderr, "%s: 0x%08lx\n", argv[2], hr); return 1; }
  FILE *o = fopen(argv[3], "wb");
  if (!o || fwrite(code->v->Ptr(code), 1, code->v->Size(code), o) != code->v->Size(code) || fclose(o)) { fprintf(stderr, "cannot write %s\n", argv[3]); return 1; }
  code->v->Release(code);
  return 0;
}
