#import <Metal/Metal.h>
// Linear BC1/2/3/7 blocks, not console-tiled data. Returns nil on invalid input.
id<MTLTexture> VIaUploadBC(id<MTLDevice> device, unsigned format, NSUInteger width, NSUInteger height, const void *bytes, NSUInteger length);
