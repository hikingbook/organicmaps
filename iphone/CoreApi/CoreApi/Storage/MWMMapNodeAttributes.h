// This file is updated for Hikingbook Pro Maps by Zheng-Xiang Ke on 2022.
#import <Foundation/Foundation.h>

typedef NS_ENUM(NSInteger, MWMMapNodeStatus) {
  MWMMapNodeStatusUndefined,
  MWMMapNodeStatusDownloading,
  MWMMapNodeStatusApplying,
  MWMMapNodeStatusInQueue,
  MWMMapNodeStatusError,
  MWMMapNodeStatusOnDiskOutOfDate,
  MWMMapNodeStatusOnDisk,
  MWMMapNodeStatusNotDownloaded,
  MWMMapNodeStatusPartly
} NS_SWIFT_NAME(MapNodeStatus);

NS_ASSUME_NONNULL_BEGIN

NS_SWIFT_NAME(CountryIdAndName)
@interface MWMCountryIdAndName : NSObject

@property(nonatomic, readonly) NSString * countryId;
@property(nonatomic, readonly) NSString * countryName;

- (instancetype)initWithCountryId:(NSString *)countryId name:(NSString *)countryName;

@end

NS_SWIFT_NAME(MapNodeAttributes)
@interface MWMMapNodeAttributes : NSObject

@property(nonatomic, readonly) NSString * countryId;
@property(nonatomic, readonly) NSUInteger totalMwmCount;
@property(nonatomic, readonly) NSUInteger downloadedMwmCount;
/// Full size of the Basic map and its terrain coverage.
@property(nonatomic, readonly) uint64_t totalSize;
@property(nonatomic, readonly) uint64_t downloadedSize;
/// Transfer size for downloading/updating this node, including terrain.
@property(nonatomic, readonly) uint64_t downloadingSize;
@property(nonatomic, readonly) NSString * nodeName;
@property(nonatomic, readonly) NSString * nodeDescription;
@property(nonatomic, readonly) MWMMapNodeStatus nodeStatus;
/// nodeStatus without the terrain: an installed map keeps its place page actions while its terrain downloads.
@property(nonatomic, readonly) MWMMapNodeStatus mapStatus;
@property(nonatomic, readonly) BOOL hasChildren;
@property(nonatomic, readonly) BOOL hasParent;
@property(nonatomic, readonly) NSArray<MWMCountryIdAndName *> * parentInfo;
@property(nonatomic, readonly, nullable) NSArray<MWMCountryIdAndName *> * topmostParentInfo;
@property(nonatomic, readonly) float downloadingProgress;
@property(nonatomic, readonly) uint64_t activeDownloadBytesReceived;
@property(nonatomic, readonly) uint64_t activeDownloadBytesTotal;
@property(nonatomic, readonly) BOOL isDownloadingTerrain;
@property(nonatomic, readonly) BOOL isDownloadingProTerrain;
@property(nonatomic, readonly) BOOL terrainDownloadFailed;

// Hikingbook Pro Maps
/// Full size of the Pro map and its terrain coverage, or zero when no Pro map is available.
@property(nonatomic, readonly) uint64_t totalHikingbookProMapSize;
@property(nonatomic, readonly) MWMMapNodeStatus hikingbookProMapNodeStatus;

@end

NS_ASSUME_NONNULL_END
