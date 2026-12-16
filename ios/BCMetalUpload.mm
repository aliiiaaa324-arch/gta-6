#import "BCMetalUpload.h"
#include "third_party/bcdec/bcdec.h"
#include <stdint.h>
#include <string.h>
id<MTLTexture> VIaUploadBC(id<MTLDevice> device, unsigned format, NSUInteger w, NSUInteger h, const void *bytes, NSUInteger length) {
 if (!device || !bytes || !w || !h || w>8192 || h>8192) return nil;
 NSUInteger blockSize = format==1 ? 8 : 16;
 if (format!=1 && format!=2 && format!=3 && format!=7) return nil;
 NSUInteger bx=(w+3)/4, by=(h+3)/4;
 if (length < bx*by*blockSize) return nil;
 NSMutableData *pixels=[NSMutableData dataWithLength:w*h*4];
 if (!pixels) return nil;
 uint8_t *dst=(uint8_t *)pixels.mutableBytes;
 const uint8_t *src=(const uint8_t *)bytes;
 for(NSUInteger y=0;y<by;y++) for(NSUInteger x=0;x<bx;x++) {
  alignas(8) uint8_t block[16]={}; alignas(8) uint8_t rgba[64]={};
  memcpy(block,src+(y*bx+x)*blockSize,blockSize);
  switch(format){case 1:bcdec_bc1(block,rgba,16);break;case 2:bcdec_bc2(block,rgba,16);break;case 3:bcdec_bc3(block,rgba,16);break;case 7:bcdec_bc7(block,rgba,16);break;}
  for(NSUInteger r=0;r<4 && y*4+r<h;r++) {NSUInteger n=MIN((NSUInteger)4,w-x*4); memcpy(dst+((y*4+r)*w+x*4)*4,rgba+r*16,n*4);}
 }
 MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:w height:h mipmapped:NO];
 d.storageMode=MTLStorageModeShared; d.usage=MTLTextureUsageShaderRead;
 id<MTLTexture> t=[device newTextureWithDescriptor:d];
 if(t) [t replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0 withBytes:dst bytesPerRow:w*4];
 return t;
}
