// Plugs a pretend monitor into the Mac for a while, to test without one. Only for the tests: Apple does not document this.
// Usage: screen <width> <height> <retina: 0 or 1> <seconds>
#import <Cocoa/Cocoa.h>

@interface CGVirtualDisplayDescriptor : NSObject
@property(retain) dispatch_queue_t queue;
@property(retain) NSString* name;
@property unsigned int maxPixelsWide, maxPixelsHigh, vendorID, productID, serialNum;
@property CGSize sizeInMillimeters;
@end
@interface CGVirtualDisplayMode : NSObject
- (instancetype)initWithWidth:(unsigned int)width height:(unsigned int)height refreshRate:(double)rate;
@end
@interface CGVirtualDisplaySettings : NSObject
@property unsigned int hiDPI;
@property(retain) NSArray* modes;
@end
@interface CGVirtualDisplay : NSObject
@property(readonly) unsigned int displayID;
- (instancetype)initWithDescriptor:(CGVirtualDisplayDescriptor*)descriptor;
- (BOOL)applySettings:(CGVirtualDisplaySettings*)settings;
@end

int main(int argc, char** argv)
{
    @autoreleasepool {
        const unsigned int width = atoi(argv[1]), height = atoi(argv[2]), retina = atoi(argv[3]);
        CGVirtualDisplayDescriptor* descriptor = [[CGVirtualDisplayDescriptor alloc] init];
        descriptor.queue = dispatch_get_main_queue();
        descriptor.name = [NSString stringWithFormat:@"Test %ux%u", width, height];
        descriptor.maxPixelsWide = width;
        descriptor.maxPixelsHigh = height;
        descriptor.sizeInMillimeters = CGSizeMake(600, 600.0 * height / width);
        descriptor.vendorID = 0x1234;
        descriptor.productID = width;
        descriptor.serialNum = height;
        CGVirtualDisplay* display = [[CGVirtualDisplay alloc] initWithDescriptor:descriptor];
        CGVirtualDisplaySettings* settings = [[CGVirtualDisplaySettings alloc] init];
        settings.hiDPI = retina;
        settings.modes = @[[[CGVirtualDisplayMode alloc] initWithWidth:width / (retina + 1) height:height / (retina + 1) refreshRate:60],
                           [[CGVirtualDisplayMode alloc] initWithWidth:width height:height refreshRate:60]];
        const BOOL done = [display applySettings:settings];
        printf("%ux%u: display %u, %s\n", width, height, display.displayID, done ? "plugged in" : "refused");
        fflush(stdout);
        [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:atoi(argv[4])]];
        return done ? 0 : 1;
    }
}
