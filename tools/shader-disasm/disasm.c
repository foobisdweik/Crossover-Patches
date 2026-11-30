/* Writes the D3DDisassemble text of each DXBC file given: <file>.asm.
 * Uses the d3dcompiler_47.dll found next to this exe (Microsoft's, not Wine's). */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
typedef struct Blob Blob;
typedef struct { void *qi, *addref; ULONG(__stdcall *Release)(Blob *); void *(__stdcall *Ptr)(Blob *); SIZE_T(__stdcall *Size)(Blob *); } BlobVtbl;
struct Blob { BlobVtbl *v; };
typedef HRESULT(WINAPI *disasm_fn)(const void *, SIZE_T, UINT, const char *, Blob **);
int main(int argc, char **argv) {
  HMODULE m = LoadLibraryA("d3dcompiler_47.dll");
  disasm_fn d = m ? (disasm_fn)GetProcAddress(m, "D3DDisassemble") : NULL;
  if (!d) { fprintf(stderr, "no D3DDisassemble\n"); return 1; }
  int fails = 0;
  for (int i = 1; i < argc; i++) {
    FILE *f = fopen(argv[i], "rb"); if (!f) { fails++; continue; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    void *buf = malloc(n); fread(buf, 1, n, f); fclose(f);
    Blob *out = NULL;
    HRESULT hr = d(buf, n, 0x4 | 0x20 /* instruction numbering and offsets, as RenoDX */, NULL, &out);
    if (FAILED(hr)) { fprintf(stderr, "%s: 0x%08lx\n", argv[i], hr); fails++; free(buf); continue; }
    char path[MAX_PATH]; snprintf(path, sizeof path, "%s.asm", argv[i]);
    FILE *o = fopen(path, "wb"); fwrite(out->v->Ptr(out), 1, out->v->Size(out), o); fclose(o);
    out->v->Release(out); free(buf);
  }
  printf("%d of %d disassembled\n", argc - 1 - fails, argc - 1);
  return fails != 0;
}
