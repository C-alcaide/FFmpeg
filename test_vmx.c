#include <stdio.h>
#include "libavcodec/avcodec.h"

int main() {
    const AVCodec *c = avcodec_find_encoder(AV_CODEC_ID_VMX);
    if (c) {
        printf("Found encoder: %s\n", c->name);
    } else {
        printf("Encoder not found\n");
    }

    c = avcodec_find_decoder(AV_CODEC_ID_VMX);
    if (c) {
        printf("Found decoder: %s\n", c->name);
    } else {
        printf("Decoder not found\n");
    }
    
    // Explicitly check iterating the list
    void *i = 0;
    const AVCodec *p;
    int count = 0;
    while ((p = av_codec_iterate(&i))) {
        count++;
        if (p->id == AV_CODEC_ID_VMX) {
             printf("Found VMX in iteration! Name: %s\n", p->name);
        }
    }
    printf("Total codecs iterated: %d\n", count);

    return 0;
}
