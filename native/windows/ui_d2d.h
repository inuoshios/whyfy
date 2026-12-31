/* Minimal C COM ABI declarations for the Direct2D, DirectWrite and WIC
 * interfaces this renderer uses. The Windows SDK headers for these APIs are
 * C++ only; defining the flat vtables here keeps native C files as C11
 * while matching the documented COM ABI. Only the slots we call are named;
 * unused slots are counted so every used slot keeps its exact index. */
#ifndef WF_UI_D2D_H
#define WF_UI_D2D_H

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <objbase.h>

#define WF_DXGI_FORMAT_B8G8R8A8_UNORM 87u

/* ---- Direct2D value types ------------------------------------------- */

typedef struct { float r, g, b, a; } D2D1_COLOR_F;
typedef struct { float x, y; } D2D1_POINT_2F;
typedef struct { float left, top, right, bottom; } D2D1_RECT_F;
typedef struct { D2D1_RECT_F rect; float radiusX, radiusY; } D2D1_ROUNDED_RECT;
typedef struct { D2D1_POINT_2F point; float radiusX, radiusY; } D2D1_ELLIPSE;
typedef struct { float m11, m12, m21, m22, dx, dy; } D2D1_MATRIX_3X2_F;
typedef struct { float position; D2D1_COLOR_F color; } D2D1_GRADIENT_STOP;
typedef struct { float opacity; D2D1_MATRIX_3X2_F transform; } D2D1_BRUSH_PROPERTIES;
typedef struct { D2D1_POINT_2F startPoint, endPoint; } D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES;
typedef struct { float dpiX, dpiY; } D2D1_SIZE_F;
typedef struct { UINT32 width, height; } D2D1_SIZE_U;

typedef enum {
    D2D1_FACTORY_TYPE_SINGLE_THREADED = 0,
    D2D1_FACTORY_TYPE_MULTI_THREADED = 1
} D2D1_FACTORY_TYPE;

typedef enum {
    D2D1_GAMMA_2_2 = 0,
    D2D1_GAMMA_1_0 = 1
} D2D1_GAMMA;

typedef enum {
    D2D1_EXTEND_MODE_CLAMP = 0,
    D2D1_EXTEND_MODE_WRAP = 1,
    D2D1_EXTEND_MODE_MIRROR = 2
} D2D1_EXTEND_MODE;

typedef enum {
    D2D1_CAP_STYLE_FLAT = 0,
    D2D1_CAP_STYLE_SQUARE = 1,
    D2D1_CAP_STYLE_ROUND = 2,
    D2D1_CAP_STYLE_TRIANGLE = 3
} D2D1_CAP_STYLE;

typedef enum {
    D2D1_LINE_JOIN_MITER = 0,
    D2D1_LINE_JOIN_BEVEL = 1,
    D2D1_LINE_JOIN_ROUND = 2,
    D2D1_LINE_JOIN_MITER_OR_BEVEL = 3
} D2D1_LINE_JOIN;

typedef enum {
    D2D1_DASH_STYLE_SOLID = 0,
    D2D1_DASH_STYLE_DASH = 1,
    D2D1_DASH_STYLE_DOT = 2,
    D2D1_DASH_STYLE_DASH_DOT = 3,
    D2D1_DASH_STYLE_DASH_DOT_DOT = 4
} D2D1_DASH_STYLE;

typedef struct {
    D2D1_CAP_STYLE startCap;
    D2D1_CAP_STYLE endCap;
    D2D1_CAP_STYLE dashCap;
    D2D1_LINE_JOIN lineJoin;
    float miterLimit;
    D2D1_DASH_STYLE dashStyle;
    float dashOffset;
} D2D1_STROKE_STYLE_PROPERTIES;

typedef enum {
    D2D1_FIGURE_BEGIN_FILLED = 0,
    D2D1_FIGURE_BEGIN_HOLLOW = 1
} D2D1_FIGURE_BEGIN;

typedef enum {
    D2D1_FIGURE_END_OPEN = 0,
    D2D1_FIGURE_END_CLOSED = 1
} D2D1_FIGURE_END;

typedef enum {
    D2D1_ANTIALIAS_MODE_PER_PRIMITIVE = 0,
    D2D1_ANTIALIAS_MODE_ALIASED = 1
} D2D1_ANTIALIAS_MODE;

typedef enum {
    D2D1_TEXT_ANTIALIAS_MODE_DEFAULT = 0,
    D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE = 1,
    D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE = 2,
    D2D1_TEXT_ANTIALIAS_MODE_ALIASED = 3
} D2D1_TEXT_ANTIALIAS_MODE;

typedef enum {
    D2D1_DRAW_TEXT_OPTIONS_NONE = 0,
    D2D1_DRAW_TEXT_OPTIONS_NO_SNAP = 1,
    D2D1_DRAW_TEXT_OPTIONS_CLIP = 2,
    D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT = 4
} D2D1_DRAW_TEXT_OPTIONS;

typedef enum {
    D2D1_ALPHA_MODE_UNKNOWN = 0,
    D2D1_ALPHA_MODE_PREMULTIPLIED = 1,
    D2D1_ALPHA_MODE_STRAIGHT = 2,
    D2D1_ALPHA_MODE_IGNORE = 3
} D2D1_ALPHA_MODE;

typedef enum {
    D2D1_RENDER_TARGET_TYPE_DEFAULT = 0,
    D2D1_RENDER_TARGET_TYPE_SOFTWARE = 1,
    D2D1_RENDER_TARGET_TYPE_HARDWARE = 2
} D2D1_RENDER_TARGET_TYPE;

typedef enum {
    D2D1_RENDER_TARGET_USAGE_NONE = 0,
    D2D1_RENDER_TARGET_USAGE_FORCE_BITMAP_REMOTING = 1,
    D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE = 2
} D2D1_RENDER_TARGET_USAGE;

typedef enum {
    D2D1_FEATURE_LEVEL_DEFAULT = 0,
    D2D1_FEATURE_LEVEL_9 = 0x9100,
    D2D1_FEATURE_LEVEL_10 = 0xA000
} D2D1_FEATURE_LEVEL;

typedef struct {
    UINT32 format; /* DXGI_FORMAT_B8G8R8A8_UNORM == 87 */
    D2D1_ALPHA_MODE alphaMode;
} D2D1_PIXEL_FORMAT;

typedef struct {
    D2D1_RENDER_TARGET_TYPE type;
    D2D1_PIXEL_FORMAT pixelFormat;
    float dpiX;
    float dpiY;
    D2D1_RENDER_TARGET_USAGE usage;
    D2D1_FEATURE_LEVEL minLevel;
} D2D1_RENDER_TARGET_PROPERTIES;

/* ---- DirectWrite value types ---------------------------------------- */

typedef enum {
    DWRITE_FACTORY_TYPE_SHARED = 0,
    DWRITE_FACTORY_TYPE_ISOLATED = 1
} DWRITE_FACTORY_TYPE;

typedef enum {
    DWRITE_FONT_WEIGHT_NORMAL = 400,
    DWRITE_FONT_WEIGHT_MEDIUM = 500,
    DWRITE_FONT_WEIGHT_SEMI_BOLD = 600,
    DWRITE_FONT_WEIGHT_BOLD = 700
} DWRITE_FONT_WEIGHT;

typedef enum { DWRITE_FONT_STYLE_NORMAL = 0, DWRITE_FONT_STYLE_OBLIQUE = 1, DWRITE_FONT_STYLE_ITALIC = 2 } DWRITE_FONT_STYLE;
typedef enum { DWRITE_FONT_STRETCH_NORMAL = 5 } DWRITE_FONT_STRETCH;
typedef enum { DWRITE_TEXT_ALIGNMENT_LEADING = 0, DWRITE_TEXT_ALIGNMENT_TRAILING = 1, DWRITE_TEXT_ALIGNMENT_CENTER = 2 } DWRITE_TEXT_ALIGNMENT;
typedef enum { DWRITE_PARAGRAPH_ALIGNMENT_NEAR = 0, DWRITE_PARAGRAPH_ALIGNMENT_FAR = 1, DWRITE_PARAGRAPH_ALIGNMENT_CENTER = 2 } DWRITE_PARAGRAPH_ALIGNMENT;
typedef enum { DWRITE_WORD_WRAPPING_WRAP = 0, DWRITE_WORD_WRAPPING_NO_WRAP = 1 } DWRITE_WORD_WRAPPING;
typedef enum { DWRITE_TRIMMING_GRANULARITY_NONE = 0, DWRITE_TRIMMING_GRANULARITY_CHARACTER = 1, DWRITE_TRIMMING_GRANULARITY_WORD = 2 } DWRITE_TRIMMING_GRANULARITY;

typedef struct {
    DWRITE_TRIMMING_GRANULARITY granularity;
    UINT32 delimiter;
    UINT32 delimiterCount;
} DWRITE_TRIMMING;

typedef struct {
    float left;
    float top;
    float width;
    float widthIncludingTrailingWhitespace;
    float height;
    float layoutWidth;
    float layoutHeight;
    UINT32 maxBidiReorderingDepth;
    UINT32 lineCount;
} DWRITE_TEXT_METRICS;

typedef struct {
    float left;
    float top;
    float right;
    float bottom;
} DWRITE_OVERHANG_METRICS;

/* ---- WIC value types ------------------------------------------------ */

typedef struct { INT x, y, width, height; } WICRect;
typedef GUID WICPixelFormatGUID;

typedef enum {
    WICBitmapNoCache = 0,
    WICBitmapCacheOnDemand = 1,
    WICBitmapCacheOnLoad = 2
} WICBitmapCreateCacheOption;

typedef enum {
    WICBitmapLockRead = 1,
    WICBitmapLockWrite = 2
} WICBitmapLockFlags;

typedef enum {
    WICBitmapEncoderCacheInMemory = 0,
    WICBitmapEncoderCacheTempFile = 1,
    WICBitmapEncoderNoCache = 2
} WICBitmapEncoderCacheOption;

/* ---- COM interface boilerplate -------------------------------------- */

#define WF_COM_UNKNOWN \
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(void *This, REFIID riid, void **ppv); \
    ULONG (STDMETHODCALLTYPE *AddRef)(void *This); \
    ULONG (STDMETHODCALLTYPE *Release)(void *This);

/* ---- WIC ------------------------------------------------------------ */

typedef struct IWICImagingFactory IWICImagingFactory;
typedef struct IWICBitmap IWICBitmap;
typedef struct IWICBitmapLock IWICBitmapLock;
typedef struct IWICStream IWICStream;
typedef struct IWICBitmapEncoder IWICBitmapEncoder;
typedef struct IWICBitmapFrameEncode IWICBitmapFrameEncode;

typedef struct IWICBitmapLockVtbl {
    WF_COM_UNKNOWN
    void *GetSize;                                                    /* 3 */
    HRESULT (STDMETHODCALLTYPE *GetStride)(IWICBitmapLock *, UINT *); /* 4 */
    HRESULT (STDMETHODCALLTYPE *GetDataPointer)(IWICBitmapLock *, UINT *, BYTE **); /* 5 */
} IWICBitmapLockVtbl;
struct IWICBitmapLock { const IWICBitmapLockVtbl *lpVtbl; };

typedef struct IWICBitmapVtbl {
    WF_COM_UNKNOWN
    void *GetSize;        /* 3 */
    void *GetPixelFormat; /* 4 */
    void *GetResolution;  /* 5 */
    void *CopyPalette;    /* 6 */
    void *CopyPixels;     /* 7 */
    HRESULT (STDMETHODCALLTYPE *Lock)(IWICBitmap *, const WICRect *, DWORD, IWICBitmapLock **); /* 8 */
    void *SetPalette;     /* 9 */
    void *SetResolution;  /* 10 */
} IWICBitmapVtbl;
struct IWICBitmap { const IWICBitmapVtbl *lpVtbl; };

typedef struct IWICStreamVtbl {
    WF_COM_UNKNOWN
    void *reserved3_13[11]; /* IStream methods: slots 3..13 */
    void *InitializeFromIStream; /* 14 */
    HRESULT (STDMETHODCALLTYPE *InitializeFromFilename)(IWICStream *, LPCWSTR, DWORD); /* 15 */
    void *InitializeFromMemory;  /* 16 */
    void *InitializeFromIStreamRegion; /* 17 */
} IWICStreamVtbl;
struct IWICStream { const IWICStreamVtbl *lpVtbl; };

typedef struct IWICBitmapEncoderVtbl {
    WF_COM_UNKNOWN
    HRESULT (STDMETHODCALLTYPE *Initialize)(IWICBitmapEncoder *, void *pIStream, WICBitmapEncoderCacheOption); /* 3 */
    void *reserved4_9[6]; /* slots 4..9 */
    HRESULT (STDMETHODCALLTYPE *CreateNewFrame)(IWICBitmapEncoder *, IWICBitmapFrameEncode **, void **); /* 10 */
    HRESULT (STDMETHODCALLTYPE *Commit)(IWICBitmapEncoder *); /* 11 */
} IWICBitmapEncoderVtbl;
struct IWICBitmapEncoder { const IWICBitmapEncoderVtbl *lpVtbl; };

typedef struct IWICBitmapFrameEncodeVtbl {
    WF_COM_UNKNOWN
    HRESULT (STDMETHODCALLTYPE *Initialize)(IWICBitmapFrameEncode *, void *); /* 3 */
    HRESULT (STDMETHODCALLTYPE *SetSize)(IWICBitmapFrameEncode *, UINT, UINT); /* 4 */
    void *SetResolution; /* 5 */
    HRESULT (STDMETHODCALLTYPE *SetPixelFormat)(IWICBitmapFrameEncode *, WICPixelFormatGUID *); /* 6 */
    void *reserved7_9[3]; /* slots 7..9 */
    HRESULT (STDMETHODCALLTYPE *WritePixels)(IWICBitmapFrameEncode *, UINT, UINT, UINT, BYTE *); /* 10 */
    void *WriteSource; /* 11 */
    HRESULT (STDMETHODCALLTYPE *Commit)(IWICBitmapFrameEncode *); /* 12 */
} IWICBitmapFrameEncodeVtbl;
struct IWICBitmapFrameEncode { const IWICBitmapFrameEncodeVtbl *lpVtbl; };

typedef struct IWICImagingFactoryVtbl {
    WF_COM_UNKNOWN
    void *reserved3_7[5]; /* slots 3..7 */
    HRESULT (STDMETHODCALLTYPE *CreateEncoder)(IWICImagingFactory *, REFGUID, const GUID *, IWICBitmapEncoder **); /* 8 */
    void *reserved9_13[5]; /* slots 9..13 */
    HRESULT (STDMETHODCALLTYPE *CreateStream)(IWICImagingFactory *, IWICStream **); /* 14 */
    void *reserved15_16[2]; /* slots 15..16 */
    HRESULT (STDMETHODCALLTYPE *CreateBitmap)(IWICImagingFactory *, UINT, UINT, REFGUID,
                                              WICBitmapCreateCacheOption, IWICBitmap **); /* 17 */
    void *reserved18_27[10];
} IWICImagingFactoryVtbl;
struct IWICImagingFactory { const IWICImagingFactoryVtbl *lpVtbl; };

/* ---- DirectWrite ---------------------------------------------------- */

typedef struct IDWriteFactory IDWriteFactory;
typedef struct IDWriteTextFormat IDWriteTextFormat;
typedef struct IDWriteTextLayout IDWriteTextLayout;
typedef struct IDWriteInlineObject IDWriteInlineObject;

typedef struct IDWriteFactoryVtbl {
    WF_COM_UNKNOWN
    void *reserved3_14[12]; /* slots 3..14 */
    HRESULT (STDMETHODCALLTYPE *CreateTextFormat)(IDWriteFactory *, const WCHAR *, void *, DWRITE_FONT_WEIGHT,
                                                  DWRITE_FONT_STYLE, DWRITE_FONT_STRETCH, float,
                                                  const WCHAR *, IDWriteTextFormat **); /* 15 */
    void *reserved16_17[2]; /* slots 16..17 */
    HRESULT (STDMETHODCALLTYPE *CreateTextLayout)(IDWriteFactory *, const WCHAR *, UINT32, IDWriteTextFormat *,
                                                  float, float, IDWriteTextLayout **); /* 18 */
    void *reserved19; /* 19 */
    HRESULT (STDMETHODCALLTYPE *CreateEllipsisTrimmingSign)(IDWriteFactory *, IDWriteTextFormat *,
                                                            IDWriteInlineObject **); /* 20 */
} IDWriteFactoryVtbl;
struct IDWriteFactory { const IDWriteFactoryVtbl *lpVtbl; };

typedef struct IDWriteTextFormatVtbl {
    WF_COM_UNKNOWN
    HRESULT (STDMETHODCALLTYPE *SetTextAlignment)(IDWriteTextFormat *, DWRITE_TEXT_ALIGNMENT); /* 3 */
    HRESULT (STDMETHODCALLTYPE *SetParagraphAlignment)(IDWriteTextFormat *, DWRITE_PARAGRAPH_ALIGNMENT); /* 4 */
    HRESULT (STDMETHODCALLTYPE *SetWordWrapping)(IDWriteTextFormat *, DWRITE_WORD_WRAPPING); /* 5 */
    void *SetReadingDirection; /* 6 */
    void *SetFlowDirection;    /* 7 */
    void *SetIncrementalTabStop; /* 8 */
    HRESULT (STDMETHODCALLTYPE *SetTrimming)(IDWriteTextFormat *, const DWRITE_TRIMMING *, IDWriteInlineObject *); /* 9 */
} IDWriteTextFormatVtbl;
struct IDWriteTextFormat { const IDWriteTextFormatVtbl *lpVtbl; };

typedef struct IDWriteTextLayoutVtbl {
    WF_COM_UNKNOWN
    void *reserved3_59[57]; /* slots 3..59 */
    HRESULT (STDMETHODCALLTYPE *GetMetrics)(IDWriteTextLayout *, DWRITE_TEXT_METRICS *); /* 60 */
    HRESULT (STDMETHODCALLTYPE *GetOverhangMetrics)(IDWriteTextLayout *, DWRITE_OVERHANG_METRICS *); /* 61 */
} IDWriteTextLayoutVtbl;
struct IDWriteTextLayout { const IDWriteTextLayoutVtbl *lpVtbl; };

typedef struct IDWriteInlineObjectVtbl {
    WF_COM_UNKNOWN
} IDWriteInlineObjectVtbl;
struct IDWriteInlineObject { const IDWriteInlineObjectVtbl *lpVtbl; };

/* ---- Direct2D ------------------------------------------------------- */

typedef struct ID2D1Factory ID2D1Factory;
typedef struct ID2D1RenderTarget ID2D1RenderTarget;
typedef struct ID2D1Brush ID2D1Brush;
typedef struct ID2D1SolidColorBrush ID2D1SolidColorBrush;
typedef struct ID2D1LinearGradientBrush ID2D1LinearGradientBrush;
typedef struct ID2D1GradientStopCollection ID2D1GradientStopCollection;
typedef struct ID2D1StrokeStyle ID2D1StrokeStyle;
typedef struct ID2D1PathGeometry ID2D1PathGeometry;
typedef struct ID2D1GeometrySink ID2D1GeometrySink;
typedef struct ID2D1Geometry ID2D1Geometry;

typedef struct ID2D1BrushVtbl {
    WF_COM_UNKNOWN
} ID2D1BrushVtbl;
struct ID2D1Brush { const ID2D1BrushVtbl *lpVtbl; };

typedef struct ID2D1SolidColorBrushVtbl {
    WF_COM_UNKNOWN
} ID2D1SolidColorBrushVtbl;
struct ID2D1SolidColorBrush { const ID2D1SolidColorBrushVtbl *lpVtbl; };

typedef struct ID2D1LinearGradientBrushVtbl {
    WF_COM_UNKNOWN
} ID2D1LinearGradientBrushVtbl;
struct ID2D1LinearGradientBrush { const ID2D1LinearGradientBrushVtbl *lpVtbl; };

typedef struct ID2D1GradientStopCollectionVtbl {
    WF_COM_UNKNOWN
} ID2D1GradientStopCollectionVtbl;
struct ID2D1GradientStopCollection { const ID2D1GradientStopCollectionVtbl *lpVtbl; };

typedef struct ID2D1StrokeStyleVtbl {
    WF_COM_UNKNOWN
} ID2D1StrokeStyleVtbl;
struct ID2D1StrokeStyle { const ID2D1StrokeStyleVtbl *lpVtbl; };

typedef struct ID2D1GeometrySinkVtbl {
    WF_COM_UNKNOWN
    void *SetFillMode;               /* 3 */
    void *SetSegmentFlags;           /* 4 */
    void (STDMETHODCALLTYPE *BeginFigure)(ID2D1GeometrySink *, D2D1_POINT_2F, D2D1_FIGURE_BEGIN); /* 5 */
    void *AddLines;                  /* 6 */
    void *AddBeziers;                /* 7 */
    void (STDMETHODCALLTYPE *EndFigure)(ID2D1GeometrySink *, D2D1_FIGURE_END); /* 8 */
    HRESULT (STDMETHODCALLTYPE *Close)(ID2D1GeometrySink *); /* 9 */
    void (STDMETHODCALLTYPE *AddLine)(ID2D1GeometrySink *, D2D1_POINT_2F); /* 10 */
    void *AddBezier;                 /* 11 */
    void *AddQuadraticBezier;        /* 12 */
    void *AddQuadraticBeziers;       /* 13 */
    void *AddArc;                    /* 14 */
} ID2D1GeometrySinkVtbl;
struct ID2D1GeometrySink { const ID2D1GeometrySinkVtbl *lpVtbl; };

typedef struct ID2D1PathGeometryVtbl {
    WF_COM_UNKNOWN
    void *GetFactory; /* 3 */
    void *reserved4_16[13]; /* ID2D1Geometry slots 4..16 */
    HRESULT (STDMETHODCALLTYPE *Open)(ID2D1PathGeometry *, ID2D1GeometrySink **); /* 17 */
} ID2D1PathGeometryVtbl;
struct ID2D1PathGeometry { const ID2D1PathGeometryVtbl *lpVtbl; };

typedef struct ID2D1RenderTargetVtbl {
    WF_COM_UNKNOWN
    void *GetFactory;                         /* 3 */
    void *CreateBitmap;                       /* 4 */
    void *CreateBitmapFromWicBitmap;          /* 5 */
    void *CreateSharedBitmap;                 /* 6 */
    void *CreateBitmapBrush;                  /* 7 */
    HRESULT (STDMETHODCALLTYPE *CreateSolidColorBrush)(ID2D1RenderTarget *, const D2D1_COLOR_F *,
                                                       const D2D1_BRUSH_PROPERTIES *, ID2D1SolidColorBrush **); /* 8 */
    HRESULT (STDMETHODCALLTYPE *CreateGradientStopCollection)(ID2D1RenderTarget *, const D2D1_GRADIENT_STOP *, UINT32,
                                                              D2D1_GAMMA, D2D1_EXTEND_MODE,
                                                              ID2D1GradientStopCollection **); /* 9 */
    HRESULT (STDMETHODCALLTYPE *CreateLinearGradientBrush)(ID2D1RenderTarget *, const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES *,
                                                           const D2D1_BRUSH_PROPERTIES *, ID2D1GradientStopCollection *,
                                                           ID2D1LinearGradientBrush **); /* 10 */
    void *CreateRadialGradientBrush;          /* 11 */
    void *CreateCompatibleRenderTarget;       /* 12 */
    void *CreateLayer;                        /* 13 */
    void *CreateMesh;                         /* 14 */
    void (STDMETHODCALLTYPE *DrawLine)(ID2D1RenderTarget *, D2D1_POINT_2F, D2D1_POINT_2F, ID2D1Brush *,
                                       float, ID2D1StrokeStyle *); /* 15 */
    void *DrawRectangle;                      /* 16 */
    void *FillRectangle;                      /* 17 */
    void (STDMETHODCALLTYPE *DrawRoundedRectangle)(ID2D1RenderTarget *, const D2D1_ROUNDED_RECT *, ID2D1Brush *,
                                                   float, ID2D1StrokeStyle *); /* 18 */
    void (STDMETHODCALLTYPE *FillRoundedRectangle)(ID2D1RenderTarget *, const D2D1_ROUNDED_RECT *, ID2D1Brush *); /* 19 */
    void (STDMETHODCALLTYPE *DrawEllipse)(ID2D1RenderTarget *, const D2D1_ELLIPSE *, ID2D1Brush *, float,
                                          ID2D1StrokeStyle *); /* 20 */
    void (STDMETHODCALLTYPE *FillEllipse)(ID2D1RenderTarget *, const D2D1_ELLIPSE *, ID2D1Brush *); /* 21 */
    void (STDMETHODCALLTYPE *DrawGeometry)(ID2D1RenderTarget *, ID2D1Geometry *, ID2D1Brush *, float,
                                           ID2D1StrokeStyle *); /* 22 */
    void (STDMETHODCALLTYPE *FillGeometry)(ID2D1RenderTarget *, ID2D1Geometry *, ID2D1Brush *, ID2D1Brush *); /* 23 */
    void *FillMesh;                           /* 24 */
    void *FillOpacityMask;                    /* 25 */
    void *DrawBitmap;                         /* 26 */
    void *DrawText;                           /* 27 */
    void (STDMETHODCALLTYPE *DrawTextLayout)(ID2D1RenderTarget *, D2D1_POINT_2F, IDWriteTextLayout *, ID2D1Brush *,
                                             D2D1_DRAW_TEXT_OPTIONS); /* 28 */
    void *DrawGlyphRun;                       /* 29 */
    void (STDMETHODCALLTYPE *SetTransform)(ID2D1RenderTarget *, const D2D1_MATRIX_3X2_F *); /* 30 */
    void *GetTransform;                       /* 31 */
    void *SetAntialiasMode;                   /* 32 */
    void *GetAntialiasMode;                   /* 33 */
    void (STDMETHODCALLTYPE *SetTextAntialiasMode)(ID2D1RenderTarget *, D2D1_TEXT_ANTIALIAS_MODE); /* 34 */
    void *GetTextAntialiasMode;               /* 35 */
    void *SetTextRenderingParams;             /* 36 */
    void *GetTextRenderingParams;             /* 37 */
    void *SetTags;                            /* 38 */
    void *GetTags;                            /* 39 */
    void *PushLayer;                          /* 40 */
    void *PopLayer;                           /* 41 */
    void *Flush;                              /* 42 */
    void *SaveDrawingState;                   /* 43 */
    void *RestoreDrawingState;                /* 44 */
    void (STDMETHODCALLTYPE *PushAxisAlignedClip)(ID2D1RenderTarget *, const D2D1_RECT_F *,
                                                  D2D1_ANTIALIAS_MODE); /* 45 */
    void (STDMETHODCALLTYPE *PopAxisAlignedClip)(ID2D1RenderTarget *); /* 46 */
    void (STDMETHODCALLTYPE *Clear)(ID2D1RenderTarget *, const D2D1_COLOR_F *); /* 47 */
    void (STDMETHODCALLTYPE *BeginDraw)(ID2D1RenderTarget *); /* 48 */
    HRESULT (STDMETHODCALLTYPE *EndDraw)(ID2D1RenderTarget *, UINT64 *, UINT64 *); /* 49 */
} ID2D1RenderTargetVtbl;
struct ID2D1RenderTarget { const ID2D1RenderTargetVtbl *lpVtbl; };

typedef struct ID2D1FactoryVtbl {
    WF_COM_UNKNOWN
    void *ReloadSystemMetrics; /* 3 */
    void *GetDesktopDpi;       /* 4 */
    void *CreateRectangleGeometry; /* 5 */
    void *CreateRoundedRectangleGeometry; /* 6 */
    void *CreateEllipseGeometry; /* 7 */
    void *CreateGeometryGroup; /* 8 */
    void *CreateTransformedGeometry; /* 9 */
    HRESULT (STDMETHODCALLTYPE *CreatePathGeometry)(ID2D1Factory *, ID2D1PathGeometry **); /* 10 */
    HRESULT (STDMETHODCALLTYPE *CreateStrokeStyle)(ID2D1Factory *, const D2D1_STROKE_STYLE_PROPERTIES *, const float *,
                                                   UINT32, ID2D1StrokeStyle **); /* 11 */
    void *CreateDrawingStateBlock; /* 12 */
    HRESULT (STDMETHODCALLTYPE *CreateWicBitmapRenderTarget)(ID2D1Factory *, IWICBitmap *,
                                                             const D2D1_RENDER_TARGET_PROPERTIES *,
                                                             ID2D1RenderTarget **); /* 13 */
} ID2D1FactoryVtbl;
struct ID2D1Factory { const ID2D1FactoryVtbl *lpVtbl; };

/* ---- Entry points and GUIDs ----------------------------------------- */

HRESULT WINAPI D2D1CreateFactory(D2D1_FACTORY_TYPE factoryType, REFIID riid,
                                 const void *pFactoryOptions, void **ppIFactory);
HRESULT WINAPI DWriteCreateFactory(DWRITE_FACTORY_TYPE factoryType, REFIID iid, IUnknown **factory);

static const GUID WF_IID_IWICImagingFactory =
    {0xec5ec8a9, 0xc395, 0x4314, {0x9c, 0x77, 0x54, 0xd7, 0xa9, 0x35, 0xff, 0x70}};
static const GUID WF_IID_ID2D1Factory =
    {0x06152247, 0x6f50, 0x465a, {0x92, 0x45, 0x11, 0x8b, 0xfd, 0x3b, 0x60, 0x07}};
static const GUID WF_IID_IDWriteFactory =
    {0xb859ee5a, 0xd838, 0x4b5b, {0xa2, 0xe8, 0x1a, 0xdc, 0x7d, 0x93, 0xdb, 0x48}};
static const GUID WF_CLSID_WICImagingFactory =
    {0x317d06e8, 0x5f24, 0x433d, {0xbd, 0xf7, 0x79, 0xce, 0x68, 0xd8, 0xab, 0xc2}};
static const GUID WF_GUID_ContainerFormatPng =
    {0x1b7cfaf4, 0x713f, 0x473c, {0xbb, 0xcd, 0x61, 0x37, 0x42, 0x5f, 0xae, 0xaf}};
static const GUID WF_GUID_WICPixelFormat32bppPBGRA =
    {0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x10}};
static const GUID WF_GUID_WICPixelFormat32bppBGRA =
    {0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x0f}};
static const GUID WF_GUID_WICPixelFormat24bppBGR =
    {0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x0c}};

#endif
