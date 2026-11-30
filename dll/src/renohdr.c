/* ---------- HDR output with RenoDX shaders (SC6VRR_RENOHDR) -------------- */

/* Included by sc6vrr.c, after swap_vtable_slots. It does what the RenoDX
 * Unreal Engine addon does, without ReShade:
 *   1. CreatePixelShader: the game's LUT builder (the shader that bakes the
 *      tone curve and color grade into a 32x32x32 lookup texture, CRC32
 *      0x2179DAD2) is created from RenoDX's HLSL instead. That shader writes
 *      values above 1.0 and reads its settings from constant buffer b13.
 *   2. CreateTexture3D: the 32x32x32 R10G10B10A2_UNORM lookup texture becomes
 *      R16G16B16A16_FLOAT, so those values above 1.0 survive.
 *   3. CreateSwapChain and ResizeBuffers: the back buffer becomes
 *      R16G16B16A16_FLOAT. DXMT shows such a swap chain as scRGB (linear,
 *      1.0 = 80 nits) in the macOS extended dynamic range (EDR) mode.
 *   4. Create*View: a view that asks for an 8- or 10-bit format on a texture
 *      that is now 16-bit float gets the 16-bit float format, because D3D11
 *      rejects a view whose format does not fit its texture.
 *   5. Present: the game image is still gamma-encoded with UI white at 1.0.
 *      RenoDX's swap chain pass copies it, decodes it, scales it to nits and
 *      writes scRGB into the back buffer.
 * The game itself stays in SDR mode (SC6VRR_HDR=0).
 *
 * The compiled shaders come from tools/shader-compile/compile.sh, as
 * <SC6VRR_RENOHDR_DIR>\0x2179DAD2.cso, swap_chain_proxy_vs.cso and
 * swap_chain_proxy_ps.cso. */

#define RENOHDR_LUT_BUILDER_CRC 0x2179DAD2u
#define RENOHDR_CB_SLOT 13 /* register(b13) in RenoDX's shared.h */

static int cfg_renohdr;
/* Test switches. cfg_renohdr_lut 0 keeps the game's LUT builder. cfg_renohdr_pass:
 * 0 = no final pass, 1 = full pass, 2 = copy and state only (no draw),
 * 3 = state and draw only (no copy). */
static int cfg_renohdr_lut = 1, cfg_renohdr_pass = 1, cfg_renohdr_trace;
static void *renohdr_lut_code, *renohdr_vs_code, *renohdr_ps_code;
static SIZE_T renohdr_lut_size, renohdr_vs_size, renohdr_ps_size;
static ID3D11PixelShader *volatile renohdr_lut_ps; /* the game's LUT builder object, created from our code */
/* The game's own LUT builder, made from the game's code next to ours. F4
 * switches between the two while the game runs, for side-by-side tests. */
static ID3D11PixelShader *volatile renohdr_lut_ps_game;
static volatile int renohdr_use_new_lut = 1;
static ID3D11Buffer *renohdr_cb;
static ID3D11VertexShader *renohdr_proxy_vs;
static ID3D11PixelShader *renohdr_proxy_ps;
static ID3D11SamplerState *renohdr_sampler;
static ID3D11Texture2D *renohdr_copy; /* the game image, read by the swap chain pass */
static ID3D11ShaderResourceView *renohdr_copy_srv;
static ID3D11RenderTargetView *renohdr_bb_rtv;
static void *renohdr_bb; /* the back buffer that renohdr_bb_rtv belongs to; no reference held */
static volatile LONG renohdr_device_hooked, renohdr_context_hooked;
static unsigned renohdr_lut_draws, renohdr_passes, renohdr_failures;
static int renohdr_objects(ID3D11Device *device);

/* The 22 floats of RenoDX's ShaderInjectData, in its order, padded to 6
 * float4 registers. Defaults are the RenoDX Unreal Engine addon's defaults
 * after its parse step (for example the slider value 50 times 0.02 = 1.0). */
static float renohdr_settings[24] = {
    3,    /* tone_map_type: 3 = RenoDRT */
    1000, /* tone_map_peak_nits */
    203,  /* tone_map_game_nits */
    203,  /* tone_map_ui_nits */
    1,    /* tone_map_gamma_correction: decode the game's sRGB with gamma 2.2 */
    0,    /* tone_map_hue_processor */
    1,    /* color_grade_strength */
    1,    /* color_grade_exposure */
    1,    /* color_grade_highlights */
    1,    /* color_grade_shadows */
    1,    /* color_grade_contrast */
    1,    /* color_grade_saturation */
    1,    /* color_grade_highlight_saturation */
    0,    /* color_grade_blowout */
    0,    /* color_grade_flare */
    65,   /* reno_drt_white_clip */
    0,    /* color_grade_color_space */
    1,    /* color_grade_hue_correction */
    1,    /* color_grade_saturation_correction */
    0.5f, /* color_grade_blowout_restoration */
    0.5f, /* color_grade_hue_shift */
    1,    /* processing_use_scrgb: the swap chain is scRGB, not HDR10 */
};

/* IID_ID3D11Texture2D, {6f15aaf2-d208-4e89-9ab4-489535d34f9c}; defined here so
 * the build needs no dxguid library. */
static const GUID kIidTexture2D = {0x6f15aaf2, 0xd208, 0x4e89, {0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c}};

/* The CRC-32 that RenoDX uses to name shaders (the zlib polynomial, over the
 * whole DXBC blob). */
static uint32_t renohdr_crc32(const void *data, SIZE_T size) {
  static uint32_t table[256];
  if (!table[1])
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t c = i;
      for (int k = 0; k < 8; k++)
        c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      table[i] = c;
    }
  uint32_t crc = 0xFFFFFFFFu;
  const uint8_t *p = data;
  for (SIZE_T i = 0; i < size; i++)
    crc = table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
  return crc ^ 0xFFFFFFFFu;
}

static void *renohdr_read_file(const char *dir, const char *name, SIZE_T *size) {
  char path[MAX_PATH + 64];
  snprintf(path, sizeof(path), "%s\\%s", dir, name);
  FILE *f = fopen(path, "rb");
  if (!f) {
    log_msg("renohdr: cannot open %s", path);
    return NULL;
  }
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  void *buf = n > 0 ? malloc((size_t)n) : NULL;
  if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) {
    log_msg("renohdr: cannot read %s", path);
    free(buf);
    buf = NULL;
  } else
    *size = (SIZE_T)n;
  fclose(f);
  return buf;
}

static float renohdr_setting(const char *name, float fallback) {
  char buf[64];
  return cfg_str(name, buf, sizeof(buf)) ? (float)atof(buf) : fallback;
}

/* Reads the shader settings from the environment or sc6vrr.ini. Runs at
 * startup and again when F3 is pressed (cfg_str reads the file each time).
 * SC6VRR_RENOHDR_S<n> sets float n of ShaderInjectData directly, for tests;
 * the named keys win over it. */
static void renohdr_read_settings(void) {
  static const float defaults[24] = {3, 1000, 203, 203, 1, 0, 1, 1, 1, 1, 1, 1, 1, 0, 0, 65, 0, 1, 1, 0.5f, 0.5f, 1};
  for (int i = 0; i < 22; i++) {
    char name[32];
    snprintf(name, sizeof(name), "SC6VRR_RENOHDR_S%d", i);
    renohdr_settings[i] = renohdr_setting(name, defaults[i]);
  }
  renohdr_settings[0] = renohdr_setting("SC6VRR_RENOHDR_TONE_MAP", renohdr_settings[0]);
  renohdr_settings[1] = renohdr_setting("SC6VRR_RENOHDR_PEAK_NITS", renohdr_settings[1]);
  renohdr_settings[2] = renohdr_setting("SC6VRR_RENOHDR_GAME_NITS", renohdr_settings[2]);
  renohdr_settings[3] = renohdr_setting("SC6VRR_RENOHDR_UI_NITS", renohdr_settings[3]);
  renohdr_settings[7] = renohdr_setting("SC6VRR_RENOHDR_EXPOSURE", renohdr_settings[7]);
  renohdr_settings[11] = renohdr_setting("SC6VRR_RENOHDR_SATURATION", renohdr_settings[11]);
}

/* Reads the settings and the compiled shaders. Returns 0 if HDR stays off. */
static int renohdr_setup(void) {
  char dir[MAX_PATH];
  if (!env_int("SC6VRR_RENOHDR", 0))
    return 0;
  if (!cfg_str("SC6VRR_RENOHDR_DIR", dir, sizeof(dir)))
    strcpy(dir, "C:\\sc6vrr-renohdr");
  renohdr_lut_code = renohdr_read_file(dir, "0x2179DAD2.cso", &renohdr_lut_size);
  renohdr_vs_code = renohdr_read_file(dir, "swap_chain_proxy_vs.cso", &renohdr_vs_size);
  renohdr_ps_code = renohdr_read_file(dir, "swap_chain_proxy_ps.cso", &renohdr_ps_size);
  if (!renohdr_lut_code || !renohdr_vs_code || !renohdr_ps_code) {
    log_msg("renohdr: shaders missing in %s; HDR off", dir);
    return 0;
  }
  cfg_renohdr_lut = env_int("SC6VRR_RENOHDR_LUT", 1);
  renohdr_use_new_lut = cfg_renohdr_lut;
  cfg_renohdr_pass = env_int("SC6VRR_RENOHDR_PASS", 1);
  cfg_renohdr_trace = env_int("SC6VRR_RENOHDR_TRACE", 0);
  if (cfg_renohdr_trace)
    log_msg("renohdr: LUT trace on");
  log_msg("renohdr: LUT builder swap %s, final pass mode %d", cfg_renohdr_lut ? "on" : "OFF (test)",
          cfg_renohdr_pass);
  renohdr_read_settings();
  log_msg("renohdr: on, shaders from %s; tone map %.0f, peak %.0f nits, game %.0f nits, UI %.0f nits, "
          "exposure %.2f, saturation %.2f",
          dir, renohdr_settings[0], renohdr_settings[1], renohdr_settings[2], renohdr_settings[3],
          renohdr_settings[7], renohdr_settings[11]);
  return 1;
}

/* An 8- or 10-bit color format that this module replaces with 16-bit float. */
static int renohdr_upgradable(DXGI_FORMAT f) {
  return f == DXGI_FORMAT_R10G10B10A2_UNORM || f == DXGI_FORMAT_R10G10B10A2_TYPELESS ||
         f == DXGI_FORMAT_R8G8B8A8_UNORM || f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
         f == DXGI_FORMAT_R8G8B8A8_TYPELESS || f == DXGI_FORMAT_B8G8R8A8_UNORM ||
         f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8A8_TYPELESS;
}

/* The format of a 2D or 3D texture; DXGI_FORMAT_UNKNOWN for anything else. */
static DXGI_FORMAT renohdr_resource_format(ID3D11Resource *resource) {
  D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
  if (!resource)
    return DXGI_FORMAT_UNKNOWN;
  resource->lpVtbl->GetType(resource, &dim);
  if (dim == D3D11_RESOURCE_DIMENSION_TEXTURE2D) {
    D3D11_TEXTURE2D_DESC d;
    ((ID3D11Texture2D *)resource)->lpVtbl->GetDesc((ID3D11Texture2D *)resource, &d);
    return d.Format;
  }
  if (dim == D3D11_RESOURCE_DIMENSION_TEXTURE3D) {
    D3D11_TEXTURE3D_DESC d;
    ((ID3D11Texture3D *)resource)->lpVtbl->GetDesc((ID3D11Texture3D *)resource, &d);
    return d.Format;
  }
  return DXGI_FORMAT_UNKNOWN;
}

/* The view format to use on `resource`: the game's own format, unless the
 * texture is 16-bit float now and the game asked for an 8- or 10-bit format. */
static DXGI_FORMAT renohdr_view_format(ID3D11Resource *resource, DXGI_FORMAT asked) {
  DXGI_FORMAT actual = renohdr_resource_format(resource);
  if (renohdr_upgradable(asked) &&
      (actual == DXGI_FORMAT_R16G16B16A16_FLOAT || actual == DXGI_FORMAT_R16G16B16A16_TYPELESS))
    return DXGI_FORMAT_R16G16B16A16_FLOAT;
  return asked;
}

/* LUT trace (SC6VRR_RENOHDR_TRACE=1): logs each distinct draw that reads or
 * writes a 32x32x32 LUT texture, with the pixel shader's CRC32 and the render
 * target. It finds which pass writes the stage floor image at stage load. */

static void *renohdr_luts[16]; /* the LUT textures; no references held */
static volatile LONG renohdr_lut_count;
static struct {
  void *ps;
  uint32_t crc;
} renohdr_ps_crcs[32768]; /* pixel shader object -> CRC32 of its code; open addressing */
static unsigned renohdr_lut_slots; /* bit n set: PS resource slot n holds a LUT */
static int renohdr_lut_slot_index[32];

static void renohdr_ps_crc_put(void *ps, uint32_t crc) {
  size_t n = sizeof(renohdr_ps_crcs) / sizeof(renohdr_ps_crcs[0]);
  size_t i = ((uintptr_t)ps >> 4) % n;
  for (size_t k = 0; k < n; k++, i = (i + 1) % n)
    if (!renohdr_ps_crcs[i].ps || renohdr_ps_crcs[i].ps == ps) {
      renohdr_ps_crcs[i].ps = ps;
      renohdr_ps_crcs[i].crc = crc;
      return;
    }
}

static uint32_t renohdr_ps_crc_get(void *ps) {
  size_t n = sizeof(renohdr_ps_crcs) / sizeof(renohdr_ps_crcs[0]);
  size_t i = ((uintptr_t)ps >> 4) % n;
  for (size_t k = 0; k < n && renohdr_ps_crcs[i].ps; k++, i = (i + 1) % n)
    if (renohdr_ps_crcs[i].ps == ps)
      return renohdr_ps_crcs[i].crc;
  return 0;
}

/* The index of `resource` in renohdr_luts, or -1. */
static int renohdr_lut_index(void *resource) {
  LONG n = renohdr_lut_count;
  for (LONG i = 0; i < n && i < 16; i++)
    if (renohdr_luts[i] == resource)
      return (int)i;
  return -1;
}

typedef HRESULT(WINAPI *renohdr_create_ps_fn)(ID3D11Device *, const void *, SIZE_T, ID3D11ClassLinkage *,
                                              ID3D11PixelShader **);
typedef HRESULT(WINAPI *renohdr_create_tex3d_fn)(ID3D11Device *, const D3D11_TEXTURE3D_DESC *,
                                                 const D3D11_SUBRESOURCE_DATA *, ID3D11Texture3D **);
typedef HRESULT(WINAPI *renohdr_create_srv_fn)(ID3D11Device *, ID3D11Resource *,
                                               const D3D11_SHADER_RESOURCE_VIEW_DESC *,
                                               ID3D11ShaderResourceView **);
typedef HRESULT(WINAPI *renohdr_create_rtv_fn)(ID3D11Device *, ID3D11Resource *, const D3D11_RENDER_TARGET_VIEW_DESC *,
                                               ID3D11RenderTargetView **);
typedef HRESULT(WINAPI *renohdr_create_uav_fn)(ID3D11Device *, ID3D11Resource *,
                                               const D3D11_UNORDERED_ACCESS_VIEW_DESC *,
                                               ID3D11UnorderedAccessView **);
typedef void(WINAPI *renohdr_ps_set_fn)(ID3D11DeviceContext *, ID3D11PixelShader *, ID3D11ClassInstance *const *,
                                        UINT);
static renohdr_create_ps_fn renohdr_orig_create_ps;
static renohdr_create_tex3d_fn renohdr_orig_create_tex3d;
static renohdr_create_srv_fn renohdr_orig_create_srv;
static renohdr_create_rtv_fn renohdr_orig_create_rtv;
static renohdr_create_uav_fn renohdr_orig_create_uav;
static renohdr_ps_set_fn renohdr_orig_ps_set;

static HRESULT renohdr_create_ps_inner(ID3D11Device *device, const void *code, SIZE_T length,
                                       ID3D11ClassLinkage *linkage, ID3D11PixelShader **out);

static HRESULT WINAPI renohdr_hook_create_ps(ID3D11Device *device, const void *code, SIZE_T length,
                                             ID3D11ClassLinkage *linkage, ID3D11PixelShader **out) {
  HRESULT hr = renohdr_create_ps_inner(device, code, length, linkage, out);
  if (cfg_renohdr_trace && SUCCEEDED(hr) && out && *out && code && length)
    renohdr_ps_crc_put(*out, renohdr_crc32(code, length));
  return hr;
}

static HRESULT renohdr_create_ps_inner(ID3D11Device *device, const void *code, SIZE_T length,
                                       ID3D11ClassLinkage *linkage, ID3D11PixelShader **out) {
  if (code && length && out && renohdr_crc32(code, length) == RENOHDR_LUT_BUILDER_CRC) {
    ID3D11PixelShader *game = NULL;
    HRESULT hg = renohdr_orig_create_ps(device, code, length, linkage, &game);
    HRESULT hr = renohdr_orig_create_ps(device, renohdr_lut_code, renohdr_lut_size, linkage, out);
    log_msg("renohdr: LUT builder 0x%08X replaced: 0x%08lx (game's copy for F4: 0x%08lx; starts with the %s one)",
            RENOHDR_LUT_BUILDER_CRC, (unsigned long)hr, (unsigned long)hg, renohdr_use_new_lut ? "new" : "game's");
    if (SUCCEEDED(hr)) {
      ID3D11PixelShader *old = renohdr_lut_ps_game;
      renohdr_lut_ps_game = SUCCEEDED(hg) ? game : NULL;
      renohdr_lut_ps = *out;
      if (old)
        old->lpVtbl->Release(old);
      return hr;
    }
    if (game)
      game->lpVtbl->Release(game);
    /* Our shader failed, so the game gets its own and the picture stays SDR. */
  }
  return renohdr_orig_create_ps(device, code, length, linkage, out);
}

static HRESULT WINAPI renohdr_hook_create_tex3d(ID3D11Device *device, const D3D11_TEXTURE3D_DESC *desc,
                                                const D3D11_SUBRESOURCE_DATA *data, ID3D11Texture3D **out) {
  /* The same rule as RenoDX's Unreal Engine addon: the 32x32x32 10-bit LUT. */
  if (desc && desc->Width == 32 && desc->Height == 32 && desc->Depth == 32 &&
      (desc->Format == DXGI_FORMAT_R10G10B10A2_UNORM || desc->Format == DXGI_FORMAT_R10G10B10A2_TYPELESS) &&
      (desc->BindFlags & D3D11_BIND_RENDER_TARGET)) {
    D3D11_TEXTURE3D_DESC copy = *desc;
    copy.Format = desc->Format == DXGI_FORMAT_R10G10B10A2_TYPELESS ? DXGI_FORMAT_R16G16B16A16_TYPELESS
                                                                   : DXGI_FORMAT_R16G16B16A16_FLOAT;
    HRESULT hr = renohdr_orig_create_tex3d(device, &copy, data, out);
    if (SUCCEEDED(hr) && out && *out) {
      LONG i = InterlockedIncrement(&renohdr_lut_count) - 1;
      if (i < 16)
        renohdr_luts[i] = *out;
    }
    log_msg("renohdr: 32x32x32 LUT texture %ld (%p) made 16-bit float: 0x%08lx", (long)renohdr_lut_count - 1,
            out ? (void *)*out : NULL, (unsigned long)hr);
    if (SUCCEEDED(hr))
      return hr;
  }
  return renohdr_orig_create_tex3d(device, desc, data, out);
}

static HRESULT WINAPI renohdr_hook_create_srv(ID3D11Device *device, ID3D11Resource *resource,
                                              const D3D11_SHADER_RESOURCE_VIEW_DESC *desc,
                                              ID3D11ShaderResourceView **out) {
  if (desc) {
    D3D11_SHADER_RESOURCE_VIEW_DESC copy = *desc;
    copy.Format = renohdr_view_format(resource, desc->Format);
    if (copy.Format != desc->Format)
      return renohdr_orig_create_srv(device, resource, &copy, out);
  }
  return renohdr_orig_create_srv(device, resource, desc, out);
}

static HRESULT WINAPI renohdr_hook_create_rtv(ID3D11Device *device, ID3D11Resource *resource,
                                              const D3D11_RENDER_TARGET_VIEW_DESC *desc, ID3D11RenderTargetView **out) {
  if (desc) {
    D3D11_RENDER_TARGET_VIEW_DESC copy = *desc;
    copy.Format = renohdr_view_format(resource, desc->Format);
    if (copy.Format != desc->Format)
      return renohdr_orig_create_rtv(device, resource, &copy, out);
  }
  return renohdr_orig_create_rtv(device, resource, desc, out);
}

static HRESULT WINAPI renohdr_hook_create_uav(ID3D11Device *device, ID3D11Resource *resource,
                                              const D3D11_UNORDERED_ACCESS_VIEW_DESC *desc,
                                              ID3D11UnorderedAccessView **out) {
  if (desc) {
    D3D11_UNORDERED_ACCESS_VIEW_DESC copy = *desc;
    copy.Format = renohdr_view_format(resource, desc->Format);
    if (copy.Format != desc->Format)
      return renohdr_orig_create_uav(device, resource, &copy, out);
  }
  return renohdr_orig_create_uav(device, resource, desc, out);
}

/* Binds the settings whenever the LUT builder is bound. Unreal never uses
 * slot b13, so nothing else overwrites it in between. */
typedef void(WINAPI *renohdr_ps_srv_fn)(ID3D11DeviceContext *, UINT, UINT, ID3D11ShaderResourceView *const *);
typedef void(WINAPI *renohdr_draw_fn)(ID3D11DeviceContext *, UINT, UINT);
typedef void(WINAPI *renohdr_draw_indexed_fn)(ID3D11DeviceContext *, UINT, UINT, INT);
static renohdr_ps_srv_fn renohdr_orig_ps_srv;
static renohdr_draw_fn renohdr_orig_draw;
static renohdr_draw_indexed_fn renohdr_orig_draw_indexed;

static void WINAPI renohdr_hook_ps_srv(ID3D11DeviceContext *ctx, UINT start, UINT count,
                                       ID3D11ShaderResourceView *const *views) {
  renohdr_orig_ps_srv(ctx, start, count, views);
  for (UINT i = 0; i < count && start + i < 32; i++) {
    unsigned bit = 1u << (start + i);
    int index = -1;
    if (views && views[i]) {
      ID3D11Resource *r = NULL;
      views[i]->lpVtbl->GetResource(views[i], &r);
      index = renohdr_lut_index(r);
      if (r)
        r->lpVtbl->Release(r);
    }
    if (index >= 0) {
      renohdr_lut_slots |= bit;
      renohdr_lut_slot_index[start + i] = index;
    } else {
      renohdr_lut_slots &= ~bit;
    }
  }
}

/* Logs a draw that reads a LUT or writes one, once per distinct combination. */
static void renohdr_trace_draw(ID3D11DeviceContext *ctx, unsigned count) {
  static struct {
    uint32_t crc;
    int read_lut, write_lut, format;
    unsigned w, h;
  } seen[96];
  static int seen_count;
  if (seen_count >= 96)
    return;
  ID3D11RenderTargetView *rtv = NULL;
  ctx->lpVtbl->OMGetRenderTargets(ctx, 1, &rtv, NULL);
  ID3D11Resource *target = NULL;
  if (rtv)
    rtv->lpVtbl->GetResource(rtv, &target);
  int write_lut = renohdr_lut_index(target);
  int read_lut = -1;
  for (int i = 0; i < 32; i++)
    if (renohdr_lut_slots & (1u << i)) {
      read_lut = renohdr_lut_slot_index[i];
      break;
    }
  if (read_lut >= 0 || write_lut >= 0) {
    ID3D11PixelShader *ps = NULL;
    ctx->lpVtbl->PSGetShader(ctx, &ps, NULL, NULL);
    uint32_t crc = renohdr_ps_crc_get(ps);
    int format = (int)renohdr_resource_format(target);
    unsigned w = 0, h = 0;
    D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
    if (target)
      target->lpVtbl->GetType(target, &dim);
    if (dim == D3D11_RESOURCE_DIMENSION_TEXTURE2D) {
      D3D11_TEXTURE2D_DESC d;
      ((ID3D11Texture2D *)target)->lpVtbl->GetDesc((ID3D11Texture2D *)target, &d);
      w = d.Width;
      h = d.Height;
    }
    int known = 0;
    for (int i = 0; i < seen_count && !known; i++)
      known = seen[i].crc == crc && seen[i].read_lut == read_lut && seen[i].write_lut == write_lut &&
              seen[i].format == format && seen[i].w == w && seen[i].h == h;
    if (!known) {
      seen[seen_count].crc = crc;
      seen[seen_count].read_lut = read_lut;
      seen[seen_count].write_lut = write_lut;
      seen[seen_count].format = format;
      seen[seen_count].w = w;
      seen[seen_count].h = h;
      seen_count++;
      log_msg("renohdr trace: ps 0x%08X (%s) reads LUT %d, writes LUT %d; target %p format %d %ux%u%s; %u vertices",
              crc, ps == renohdr_lut_ps ? "new LUT builder" : ps == renohdr_lut_ps_game ? "game LUT builder" : "game",
              read_lut, write_lut, (void *)target, format, w, h, target && target == renohdr_bb ? " (back buffer)" : "",
              count);
    }
    if (ps)
      ps->lpVtbl->Release(ps);
  }
  if (target)
    target->lpVtbl->Release(target);
  if (rtv)
    rtv->lpVtbl->Release(rtv);
}

static void WINAPI renohdr_hook_draw(ID3D11DeviceContext *ctx, UINT count, UINT start) {
  renohdr_trace_draw(ctx, count);
  renohdr_orig_draw(ctx, count, start);
}

static void WINAPI renohdr_hook_draw_indexed(ID3D11DeviceContext *ctx, UINT count, UINT start, INT base) {
  renohdr_trace_draw(ctx, count);
  renohdr_orig_draw_indexed(ctx, count, start, base);
}

static void WINAPI renohdr_hook_ps_set(ID3D11DeviceContext *ctx, ID3D11PixelShader *shader,
                                       ID3D11ClassInstance *const *instances, UINT count) {
  if (shader && shader == renohdr_lut_ps && !renohdr_use_new_lut && renohdr_lut_ps_game) {
    renohdr_orig_ps_set(ctx, renohdr_lut_ps_game, instances, count);
    return;
  }
  renohdr_orig_ps_set(ctx, shader, instances, count);
  if (shader && shader == renohdr_lut_ps) {
    ID3D11Device *device = NULL;
    ctx->lpVtbl->GetDevice(ctx, &device);
    if (device && renohdr_objects(device)) {
      ctx->lpVtbl->PSSetConstantBuffers(ctx, RENOHDR_CB_SLOT, 1, &renohdr_cb);
      renohdr_lut_draws++;
    }
    if (device)
      device->lpVtbl->Release(device);
  }
}

/* Called from hook_create_device, before the capture hooks go in, so that a
 * capture records the game's own shader and not ours. */
static ID3D11Device *renohdr_objects_device; /* the device that owns the objects below; no reference held */

static void renohdr_release_objects(void) {
  IUnknown *objects[] = {(IUnknown *)renohdr_cb, (IUnknown *)renohdr_proxy_vs, (IUnknown *)renohdr_proxy_ps,
                         (IUnknown *)renohdr_sampler};
  for (size_t i = 0; i < sizeof(objects) / sizeof(objects[0]); i++)
    if (objects[i])
      objects[i]->lpVtbl->Release(objects[i]);
  renohdr_cb = NULL;
  renohdr_proxy_vs = NULL;
  renohdr_proxy_ps = NULL;
  renohdr_sampler = NULL;
  renohdr_objects_device = NULL;
}

/* Makes the settings buffer, the pass shaders and the sampler on `device`.
 * Unreal creates a short-lived probe device before the real one, and a D3D11
 * object works only on the device that created it: drawing with objects from
 * the probe device stalled the GPU queue (2026-11-17). So the objects are made
 * from the device of the back buffer, and made again if that device changes. */
static int renohdr_objects(ID3D11Device *device) {
  if (renohdr_objects_device == device && renohdr_proxy_ps)
    return 1;
  renohdr_release_objects();
  D3D11_BUFFER_DESC bd = {sizeof(renohdr_settings), D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
  D3D11_SUBRESOURCE_DATA init = {renohdr_settings, 0, 0};
  D3D11_SAMPLER_DESC sd = {D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP,
                           D3D11_TEXTURE_ADDRESS_CLAMP, 0, 1, D3D11_COMPARISON_NEVER, {0, 0, 0, 0}, 0,
                           D3D11_FLOAT32_MAX};
  HRESULT a = device->lpVtbl->CreateBuffer(device, &bd, &init, &renohdr_cb);
  HRESULT b = device->lpVtbl->CreateVertexShader(device, renohdr_vs_code, renohdr_vs_size, NULL, &renohdr_proxy_vs);
  HRESULT c = device->lpVtbl->CreatePixelShader(device, renohdr_ps_code, renohdr_ps_size, NULL, &renohdr_proxy_ps);
  HRESULT d = device->lpVtbl->CreateSamplerState(device, &sd, &renohdr_sampler);
  if (FAILED(a) || FAILED(b) || FAILED(c) || FAILED(d)) {
    if (renohdr_failures++ < 5)
      log_msg("renohdr: pass objects failed (buffer 0x%08lx, vs 0x%08lx, ps 0x%08lx, sampler 0x%08lx)",
              (unsigned long)a, (unsigned long)b, (unsigned long)c, (unsigned long)d);
    renohdr_release_objects();
    return 0;
  }
  renohdr_objects_device = device;
  log_msg("renohdr: pass objects made on device %p", (void *)device);
  return 1;
}

static void renohdr_device(ID3D11Device *device) {
  if (!cfg_renohdr || !device || InterlockedCompareExchange(&renohdr_device_hooked, 1, 0))
    return;
  static const int slots[5] = {DEVICE_SLOT(CreatePixelShader), DEVICE_SLOT(CreateTexture3D),
                               DEVICE_SLOT(CreateShaderResourceView), DEVICE_SLOT(CreateRenderTargetView),
                               DEVICE_SLOT(CreateUnorderedAccessView)};
  static const char *const names[5] = {"renohdr ps", "renohdr tex3d", "renohdr srv", "renohdr rtv", "renohdr uav"};
  void *hooks[5] = {renohdr_hook_create_ps, renohdr_hook_create_tex3d, renohdr_hook_create_srv,
                    renohdr_hook_create_rtv, renohdr_hook_create_uav};
  void *originals[5];
  if (!swap_vtable_slots(*(void ***)device, slots, hooks, originals, 5, names)) {
    cfg_renohdr = 0;
    return;
  }
  renohdr_orig_create_ps = (renohdr_create_ps_fn)originals[0];
  renohdr_orig_create_tex3d = (renohdr_create_tex3d_fn)originals[1];
  renohdr_orig_create_srv = (renohdr_create_srv_fn)originals[2];
  renohdr_orig_create_rtv = (renohdr_create_rtv_fn)originals[3];
  renohdr_orig_create_uav = (renohdr_create_uav_fn)originals[4];

  ID3D11DeviceContext *ctx = NULL;
  device->lpVtbl->GetImmediateContext(device, &ctx);
  if (ctx && !InterlockedCompareExchange(&renohdr_context_hooked, 1, 0)) {
    static const int ctx_slots[1] = {CONTEXT_SLOT(PSSetShader)};
    static const char *const ctx_names[1] = {"renohdr PSSetShader"};
    void *ctx_hooks[1] = {renohdr_hook_ps_set}, *ctx_originals[1];
    if (swap_vtable_slots(*(void ***)ctx, ctx_slots, ctx_hooks, ctx_originals, 1, ctx_names))
      renohdr_orig_ps_set = (renohdr_ps_set_fn)ctx_originals[0];
    else
      cfg_renohdr = 0;
    if (cfg_renohdr && cfg_renohdr_trace) {
      static const int trace_slots[3] = {CONTEXT_SLOT(PSSetShaderResources), CONTEXT_SLOT(Draw),
                                         CONTEXT_SLOT(DrawIndexed)};
      static const char *const trace_names[3] = {"renohdr trace srv", "renohdr trace Draw",
                                                 "renohdr trace DrawIndexed"};
      void *trace_hooks[3] = {renohdr_hook_ps_srv, renohdr_hook_draw, renohdr_hook_draw_indexed}, *trace_orig[3];
      if (swap_vtable_slots(*(void ***)ctx, trace_slots, trace_hooks, trace_orig, 3, trace_names)) {
        renohdr_orig_ps_srv = (renohdr_ps_srv_fn)trace_orig[0];
        renohdr_orig_draw = (renohdr_draw_fn)trace_orig[1];
        renohdr_orig_draw_indexed = (renohdr_draw_indexed_fn)trace_orig[2];
      } else {
        cfg_renohdr_trace = 0;
      }
    }
  }
  if (ctx)
    ctx->lpVtbl->Release(ctx);
  log_msg("renohdr: device hooks %s", cfg_renohdr ? "installed" : "failed; HDR off");
}

/* Called before the real CreateSwapChain. */
static void renohdr_swapchain_desc(DXGI_SWAP_CHAIN_DESC *desc) {
  if (!cfg_renohdr || !desc || !renohdr_upgradable(desc->BufferDesc.Format))
    return;
  log_msg("renohdr: swap chain format %d -> %d (16-bit float, scRGB)", desc->BufferDesc.Format,
          DXGI_FORMAT_R16G16B16A16_FLOAT);
  desc->BufferDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
}

/* ResizeBuffers fails while any view of the old back buffer exists. */
static void renohdr_release_targets(void) {
  if (renohdr_bb_rtv)
    renohdr_bb_rtv->lpVtbl->Release(renohdr_bb_rtv);
  if (renohdr_copy_srv)
    renohdr_copy_srv->lpVtbl->Release(renohdr_copy_srv);
  if (renohdr_copy)
    renohdr_copy->lpVtbl->Release(renohdr_copy);
  renohdr_bb_rtv = NULL;
  renohdr_copy_srv = NULL;
  renohdr_copy = NULL;
  renohdr_bb = NULL;
}

typedef HRESULT(WINAPI *renohdr_resize_fn)(IDXGISwapChain *, UINT, UINT, UINT, DXGI_FORMAT, UINT);
static renohdr_resize_fn renohdr_orig_resize;

static HRESULT WINAPI renohdr_hook_resize(IDXGISwapChain *sc, UINT count, UINT width, UINT height,
                                          DXGI_FORMAT format, UINT flags) {
  renohdr_release_targets();
  if (cfg_renohdr && renohdr_upgradable(format))
    format = DXGI_FORMAT_R16G16B16A16_FLOAT;
  HRESULT hr = renohdr_orig_resize(sc, count, width, height, format, flags);
  log_msg("renohdr: ResizeBuffers(%u x %u, format %d): 0x%08lx", width, height, format, (unsigned long)hr);
  return hr;
}

/* Called from hook_swapchain, once. */
static void renohdr_hook_swapchain(void **vtable) {
  if (!cfg_renohdr)
    return;
  static const int slots[1] = {offsetof(IDXGISwapChainVtbl, ResizeBuffers) / sizeof(void *)};
  static const char *const names[1] = {"renohdr ResizeBuffers"};
  void *hooks[1] = {renohdr_hook_resize}, *originals[1];
  if (swap_vtable_slots(vtable, slots, hooks, originals, 1, names))
    renohdr_orig_resize = (renohdr_resize_fn)originals[0];
}

/* Makes the copy texture and the back buffer view for the current back
 * buffer. Returns 0 if the pass cannot run this frame. */
static int renohdr_targets(ID3D11Device *device, ID3D11Texture2D *bb, const D3D11_TEXTURE2D_DESC *bd) {
  if (renohdr_bb == bb && renohdr_bb_rtv && renohdr_copy_srv)
    return 1;
  renohdr_release_targets();
  D3D11_TEXTURE2D_DESC cd = *bd;
  cd.MipLevels = 1;
  cd.ArraySize = 1;
  cd.SampleDesc.Count = 1;
  cd.SampleDesc.Quality = 0;
  cd.Usage = D3D11_USAGE_DEFAULT;
  cd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  cd.CPUAccessFlags = 0;
  cd.MiscFlags = 0;
  D3D11_RENDER_TARGET_VIEW_DESC rd = {.Format = DXGI_FORMAT_R16G16B16A16_FLOAT,
                                     .ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D};
  HRESULT a = device->lpVtbl->CreateTexture2D(device, &cd, NULL, &renohdr_copy);
  HRESULT b = SUCCEEDED(a) ? device->lpVtbl->CreateShaderResourceView(device, (ID3D11Resource *)renohdr_copy, NULL,
                                                                      &renohdr_copy_srv)
                           : a;
  HRESULT c = SUCCEEDED(b) ? device->lpVtbl->CreateRenderTargetView(device, (ID3D11Resource *)bb, &rd,
                                                                    &renohdr_bb_rtv)
                           : b;
  if (FAILED(c)) {
    if (renohdr_failures++ < 5)
      log_msg("renohdr: swap chain pass targets failed (texture 0x%08lx, srv 0x%08lx, rtv 0x%08lx)",
              (unsigned long)a, (unsigned long)b, (unsigned long)c);
    renohdr_release_targets();
    return 0;
  }
  renohdr_bb = bb;
  log_msg("renohdr: swap chain pass targets ready, %u x %u", bd->Width, bd->Height);
  return 1;
}

/* RenoDX's swap chain pass, run just before Present. Unreal keeps a cache of
 * the state it has bound and skips calls that would not change it, so every
 * piece of state that this pass changes is read first and put back after. */
/* F4 switches the LUT builder; F3 reloads the settings. Runs at Present, on
 * the thread that uses the immediate context, so releasing the settings
 * buffer here cannot race a draw. */
static void renohdr_keys(void) {
  static int f3_was, f4_was;
  int f3 = (GetAsyncKeyState(VK_F3) & 0x8000) != 0, f4 = (GetAsyncKeyState(VK_F4) & 0x8000) != 0;
  if (f4 && !f4_was) {
    renohdr_use_new_lut = !renohdr_use_new_lut;
    log_msg("renohdr: F4: %s LUT builder", renohdr_use_new_lut ? "new (RenoDX)" : "game's");
  }
  if (f3 && !f3_was) {
    renohdr_read_settings();
    renohdr_release_objects(); /* the next use makes the settings buffer again */
    char line[512];
    int n = 0;
    for (int i = 0; i < 22 && n < (int)sizeof(line) - 16; i++)
      n += snprintf(line + n, sizeof(line) - n, "%s%g", i ? " " : "", renohdr_settings[i]);
    log_msg("renohdr: F3: settings reloaded: %s", line);
  }
  f3_was = f3;
  f4_was = f4;
}

static void renohdr_present(IDXGISwapChain *sc) {
  if (!cfg_renohdr)
    return;
  renohdr_keys();
  if (!cfg_renohdr_pass)
    return;
  LARGE_INTEGER t0, t1, freq;
  QueryPerformanceCounter(&t0);
  ID3D11Texture2D *bb = NULL;
  if (FAILED(sc->lpVtbl->GetBuffer(sc, 0, &kIidTexture2D, (void **)&bb)) || !bb)
    return;
  D3D11_TEXTURE2D_DESC bd;
  bb->lpVtbl->GetDesc(bb, &bd);
  ID3D11Device *device = NULL;
  bb->lpVtbl->GetDevice(bb, &device);
  ID3D11DeviceContext *ctx = NULL;
  if (device)
    device->lpVtbl->GetImmediateContext(device, &ctx);
  if (!ctx || bd.Format != DXGI_FORMAT_R16G16B16A16_FLOAT || bd.SampleDesc.Count != 1 ||
      !renohdr_objects(device) || !renohdr_targets(device, bb, &bd))
    goto done;

  /* Read the state that the pass changes. */
  ID3D11InputLayout *il;
  D3D11_PRIMITIVE_TOPOLOGY topo;
  ID3D11VertexShader *vs;
  ID3D11HullShader *hs;
  ID3D11DomainShader *ds;
  ID3D11GeometryShader *gs;
  ID3D11PixelShader *ps;
  ID3D11ShaderResourceView *srv;
  ID3D11SamplerState *smp;
  ID3D11Buffer *cb;
  ID3D11RasterizerState *rs;
  ID3D11BlendState *blend;
  FLOAT blend_factor[4];
  UINT sample_mask, stencil_ref, vp_count = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
  ID3D11DepthStencilState *dss;
  ID3D11RenderTargetView *rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
  ID3D11DepthStencilView *dsv;
  D3D11_VIEWPORT vps[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
  UINT n0 = 0;
  ctx->lpVtbl->IAGetInputLayout(ctx, &il);
  ctx->lpVtbl->IAGetPrimitiveTopology(ctx, &topo);
  ctx->lpVtbl->VSGetShader(ctx, &vs, NULL, &n0);
  ctx->lpVtbl->HSGetShader(ctx, &hs, NULL, &n0);
  ctx->lpVtbl->DSGetShader(ctx, &ds, NULL, &n0);
  ctx->lpVtbl->GSGetShader(ctx, &gs, NULL, &n0);
  ctx->lpVtbl->PSGetShader(ctx, &ps, NULL, &n0);
  ctx->lpVtbl->PSGetShaderResources(ctx, 0, 1, &srv);
  ctx->lpVtbl->PSGetSamplers(ctx, 0, 1, &smp);
  ctx->lpVtbl->PSGetConstantBuffers(ctx, RENOHDR_CB_SLOT, 1, &cb);
  ctx->lpVtbl->RSGetState(ctx, &rs);
  ctx->lpVtbl->RSGetViewports(ctx, &vp_count, vps);
  ctx->lpVtbl->OMGetBlendState(ctx, &blend, blend_factor, &sample_mask);
  ctx->lpVtbl->OMGetDepthStencilState(ctx, &dss, &stencil_ref);
  ctx->lpVtbl->OMGetRenderTargets(ctx, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, &dsv);

  /* Copy the game image, then draw one triangle that covers the screen. */
  if (cfg_renohdr_pass != 3)
    ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)renohdr_copy, (ID3D11Resource *)bb);
  D3D11_VIEWPORT vp = {0, 0, (FLOAT)bd.Width, (FLOAT)bd.Height, 0, 1};
  ctx->lpVtbl->OMSetRenderTargets(ctx, 1, &renohdr_bb_rtv, NULL);
  ctx->lpVtbl->OMSetBlendState(ctx, NULL, NULL, 0xFFFFFFFF);
  ctx->lpVtbl->OMSetDepthStencilState(ctx, NULL, 0);
  ctx->lpVtbl->RSSetState(ctx, NULL);
  ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);
  ctx->lpVtbl->IASetInputLayout(ctx, NULL);
  ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ctx->lpVtbl->VSSetShader(ctx, renohdr_proxy_vs, NULL, 0);
  ctx->lpVtbl->HSSetShader(ctx, NULL, NULL, 0);
  ctx->lpVtbl->DSSetShader(ctx, NULL, NULL, 0);
  ctx->lpVtbl->GSSetShader(ctx, NULL, NULL, 0);
  ctx->lpVtbl->PSSetShader(ctx, renohdr_proxy_ps, NULL, 0);
  ctx->lpVtbl->PSSetShaderResources(ctx, 0, 1, &renohdr_copy_srv);
  ctx->lpVtbl->PSSetSamplers(ctx, 0, 1, &renohdr_sampler);
  ctx->lpVtbl->PSSetConstantBuffers(ctx, RENOHDR_CB_SLOT, 1, &renohdr_cb);
  if (cfg_renohdr_pass != 2)
    ctx->lpVtbl->Draw(ctx, 3, 0);
  renohdr_passes++;

  /* Put the state back, and drop the references that the Get calls added. */
  ctx->lpVtbl->IASetInputLayout(ctx, il);
  ctx->lpVtbl->IASetPrimitiveTopology(ctx, topo);
  ctx->lpVtbl->VSSetShader(ctx, vs, NULL, 0);
  ctx->lpVtbl->HSSetShader(ctx, hs, NULL, 0);
  ctx->lpVtbl->DSSetShader(ctx, ds, NULL, 0);
  ctx->lpVtbl->GSSetShader(ctx, gs, NULL, 0);
  ctx->lpVtbl->PSSetShader(ctx, ps, NULL, 0);
  ctx->lpVtbl->PSSetShaderResources(ctx, 0, 1, &srv);
  ctx->lpVtbl->PSSetSamplers(ctx, 0, 1, &smp);
  ctx->lpVtbl->PSSetConstantBuffers(ctx, RENOHDR_CB_SLOT, 1, &cb);
  ctx->lpVtbl->RSSetState(ctx, rs);
  ctx->lpVtbl->RSSetViewports(ctx, vp_count, vps);
  ctx->lpVtbl->OMSetBlendState(ctx, blend, blend_factor, sample_mask);
  ctx->lpVtbl->OMSetDepthStencilState(ctx, dss, stencil_ref);
  ctx->lpVtbl->OMSetRenderTargets(ctx, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, dsv);
  IUnknown *refs[] = {(IUnknown *)il, (IUnknown *)vs,  (IUnknown *)hs,    (IUnknown *)ds,  (IUnknown *)gs,
                      (IUnknown *)ps, (IUnknown *)srv, (IUnknown *)smp,   (IUnknown *)cb,  (IUnknown *)rs,
                      (IUnknown *)blend, (IUnknown *)dss, (IUnknown *)dsv};
  for (size_t i = 0; i < sizeof(refs) / sizeof(refs[0]); i++)
    if (refs[i])
      refs[i]->lpVtbl->Release(refs[i]);
  for (int i = 0; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; i++)
    if (rtvs[i])
      rtvs[i]->lpVtbl->Release(rtvs[i]);
  QueryPerformanceCounter(&t1);
  QueryPerformanceFrequency(&freq);
  /* The first 20 passes, then every 600th: enough to see where a stall starts. */
  if (renohdr_passes <= 20 || renohdr_passes % 600 == 0)
    log_msg("renohdr: pass %u took %.3f ms on the CPU; LUT builder bound %u times so far", renohdr_passes,
            (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart, renohdr_lut_draws);

done:
  if (ctx)
    ctx->lpVtbl->Release(ctx);
  if (device)
    device->lpVtbl->Release(device);
  bb->lpVtbl->Release(bb);
}
