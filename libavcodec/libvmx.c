/*
* interface to the VMX codec
*/

#include "avcodec.h"
#include "codec_internal.h"
#include "decode.h"
#include "encode.h"
#include "internal.h"
#include "vmxcodec.h"

// Compatibility wrappers for older FFmpeg versions or specific build environments
#ifndef AV_CODEC_CAP_DR1
#define AV_CODEC_CAP_DR1 0x0002
#endif

typedef struct LibVMXContext {
    AVClass *class;
    VMX_INSTANCE *vmx;
    int profile;
    int quality;
} LibVMXContext;

static av_cold int log_vmx_error(AVCodecContext *avctx, VMX_ERR err, const char *msg) {
    if (err != VMX_ERR_OK) {
        av_log(avctx, AV_LOG_ERROR, "%s: %d\n", msg, err);
        return AVERROR_EXTERNAL;
    }
    return 0;
}

static av_cold int libvmx_init(AVCodecContext *avctx)
{
    LibVMXContext *ctx = avctx->priv_data;
    VMX_SIZE dim = {avctx->width, avctx->height};
    VMX_PROFILE profile = VMX_PROFILE_DEFAULT;
    VMX_COLORSPACE csp = VMX_COLORSPACE_BT709; 
    
    if (avctx->colorspace == AVCOL_SPC_BT470BG || avctx->colorspace == AVCOL_SPC_SMPTE170M) {
        csp = VMX_COLORSPACE_BT601;
    }
    
    // Simple profile mapping logic
    if (avctx->profile != AV_PROFILE_UNKNOWN) {
        // Map FFmpeg profile to VMX profile if possible, otherwise use default
        // For now, default to SQ/HQ based on some logic or leave default
        // VMX_PROFILE_DEFAULT is usually fine.
    }
    
    ctx->vmx = VMX_Create(dim, profile, csp);
    if (!ctx->vmx) {
        av_log(avctx, AV_LOG_ERROR, "Failed to create VMX instance\n");
        return AVERROR_EXTERNAL;
    }
    
    if (avctx->thread_count > 0)
        VMX_SetThreads(ctx->vmx, avctx->thread_count);

    // Set parameters
    if (avctx->global_quality > 0)
        VMX_SetQuality(ctx->vmx, avctx->global_quality);

    return 0;
}

static av_cold int libvmx_close(AVCodecContext *avctx)
{
    LibVMXContext *ctx = avctx->priv_data;
    if (ctx->vmx) {
        VMX_Destroy(ctx->vmx);
        ctx->vmx = NULL;
    }
    return 0;
}

static int libvmx_encode_frame(AVCodecContext *avctx, AVPacket *pkt,
                               const AVFrame *frame, int *got_packet)
{
    LibVMXContext *ctx = avctx->priv_data;
    int ret;
    VMX_ERR err = VMX_ERR_OK;
    int interlaced = (frame->flags & AV_FRAME_FLAG_INTERLACED) ? 1 : 0;
    
    // Estimate size - VMX is intra, we can be generous with buffer.
    // 4 bytes per pixel is safe max.
    int max_size = avctx->width * avctx->height * 4 + 4096; 
    if ((ret = ff_alloc_packet(avctx, pkt, max_size)) < 0)
        return ret;

    if (avctx->pix_fmt == AV_PIX_FMT_BGRA) {
        err = VMX_EncodeBGRA(ctx->vmx, frame->data[0], frame->linesize[0], interlaced);
    } else if (avctx->pix_fmt == AV_PIX_FMT_BGR0) {
        err = VMX_EncodeBGRX(ctx->vmx, frame->data[0], frame->linesize[0], interlaced);
    } else if (avctx->pix_fmt == AV_PIX_FMT_UYVY422) {
        err = VMX_EncodeUYVY(ctx->vmx, frame->data[0], frame->linesize[0], interlaced);
    } else if (avctx->pix_fmt == AV_PIX_FMT_YUYV422) {
        err = VMX_EncodeYUY2(ctx->vmx, frame->data[0], frame->linesize[0], interlaced);
    } else {
         av_log(avctx, AV_LOG_ERROR, "Unsupported pixel format\n");
         return AVERROR(EINVAL);
    }

    if (err != VMX_ERR_OK) return log_vmx_error(avctx, err, "Encoding error");

    // Retrieve encoded data
    int encoded_size = VMX_SaveTo(ctx->vmx, pkt->data, max_size);
    if (encoded_size <= 0) {
         av_log(avctx, AV_LOG_ERROR, "VMX save error or empty\n");
         return AVERROR_EXTERNAL;
    }

    pkt->size = encoded_size;
    *got_packet = 1;

    return 0;
}

static int libvmx_decode_frame(AVCodecContext *avctx, AVFrame *frame,
                               int *got_frame, AVPacket *avpkt)
{
    LibVMXContext *ctx = avctx->priv_data;
    VMX_ERR err;
    int ret;

    if (!avpkt->size) return 0;

    err = VMX_LoadFrom(ctx->vmx, avpkt->data, avpkt->size);
    if (err != VMX_ERR_OK) return log_vmx_error(avctx, err, "Load error");

    if ((ret = ff_get_buffer(avctx, frame, 0)) < 0)
        return ret;

    // Decode to configured pixel format
    // Theoretically VMX instance knows what format it holds, but we must output what avctx expects
    if (avctx->pix_fmt == AV_PIX_FMT_BGRA) {
        err = VMX_DecodeBGRA(ctx->vmx, frame->data[0], frame->linesize[0]);
    } else if (avctx->pix_fmt == AV_PIX_FMT_BGR0) {
        err = VMX_DecodeBGRX(ctx->vmx, frame->data[0], frame->linesize[0]);
    } else if (avctx->pix_fmt == AV_PIX_FMT_UYVY422) {
        err = VMX_DecodeUYVY(ctx->vmx, frame->data[0], frame->linesize[0]);
    } else if (avctx->pix_fmt == AV_PIX_FMT_YUYV422) {
        err = VMX_DecodeYUY2(ctx->vmx, frame->data[0], frame->linesize[0]);
    } else {
         av_log(avctx, AV_LOG_ERROR, "Unsupported pixel format\n");
         return AVERROR(EINVAL);
    }
    
    if (err != VMX_ERR_OK) return log_vmx_error(avctx, err, "Decoding error");
    
    frame->pict_type = AV_PICTURE_TYPE_I;
    frame->flags |= AV_FRAME_FLAG_KEY;
    *got_frame = 1;

    return avpkt->size;
}

static const AVClass libvmx_class = {
    .class_name = "libvmx",
    .item_name  = av_default_item_name,
    .version    = LIBAVUTIL_VERSION_INT,
};

const FFCodec ff_libvmx_encoder = {
    .p.name           = "libvmx",
    .p.long_name      = NULL_IF_CONFIG_SMALL("VMX (libvmx)"),
    .p.type           = AVMEDIA_TYPE_VIDEO,
    .p.id             = AV_CODEC_ID_VMX,
    .p.priv_class     = &libvmx_class,
    .priv_data_size = sizeof(LibVMXContext),
    .init           = libvmx_init,
    FF_CODEC_ENCODE_CB(libvmx_encode_frame),
    .close          = libvmx_close,
    .p.pix_fmts     = (const enum AVPixelFormat[]){ 
        AV_PIX_FMT_UYVY422, AV_PIX_FMT_YUYV422, 
        AV_PIX_FMT_BGRA, AV_PIX_FMT_BGR0, 
        AV_PIX_FMT_NONE 
    },
    .caps_internal  = FF_CODEC_CAP_INIT_CLEANUP,
};

const FFCodec ff_libvmx_decoder = {
    .p.name           = "libvmx",
    .p.long_name      = NULL_IF_CONFIG_SMALL("VMX (libvmx)"),
    .p.type           = AVMEDIA_TYPE_VIDEO,
    .p.id             = AV_CODEC_ID_VMX,
    .p.priv_class     = &libvmx_class,
    .priv_data_size = sizeof(LibVMXContext),
    .init           = libvmx_init,
    FF_CODEC_DECODE_CB(libvmx_decode_frame),
    .close          = libvmx_close,
    .p.capabilities = AV_CODEC_CAP_DR1,
    .p.pix_fmts     = (const enum AVPixelFormat[]){ 
        AV_PIX_FMT_UYVY422, AV_PIX_FMT_YUYV422, 
        AV_PIX_FMT_BGRA, AV_PIX_FMT_BGR0, 
        AV_PIX_FMT_NONE 
    },
    .caps_internal  = FF_CODEC_CAP_INIT_CLEANUP,
};
