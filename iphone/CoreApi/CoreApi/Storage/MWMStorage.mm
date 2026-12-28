// This file is updated for Hikingbook Pro Maps by Zheng-Xiang Ke on 2022.
#import "MWMStorage.h"
#import "MWMMapNodeAttributes+Core.h"
#import "MWMMapUpdateInfo+Core.h"

#include <CoreApi/Framework.h>

#include "storage/country_info_getter.hpp"
#include "storage/storage_helpers.hpp"

NSErrorDomain const kStorageErrorDomain = @"com.mapswithme.storage";

NSInteger const kStorageNotEnoughSpace = 1;
NSInteger const kStorageNoConnection = 2;
NSInteger const kStorageCellularForbidden = 3;
NSInteger const kStorageRoutingActive = 4;
NSInteger const kStorageHaveUnsavedEdits = 5;

using namespace storage;

@interface MWMStorage ()

@property(nonatomic, strong) NSHashTable<id<MWMStorageObserver>> * observers;

@end

@implementation MWMStorage

+ (instancetype)sharedStorage
{
  static MWMStorage * instance;
  static dispatch_once_t onceToken;
  dispatch_once(&onceToken, ^{ instance = [[self alloc] init]; });
  return instance;
}

- (instancetype)init
{
  self = [super init];
  if (self)
  {
    _observers = [NSHashTable weakObjectsHashTable];
    NSHashTable * observers = _observers;

    GetFramework().GetStorage().Subscribe(
        [observers](CountryId const & countryId)
    {
      // A copy is created, because MWMMapDownloadDialog is unsubscribed inside this notification with
      // NSGenericException', reason: '*** Collection <NSConcreteHashTable> was mutated while being enumerated.'
      NSHashTable * observersCopy = [observers copy];
      for (id<MWMStorageObserver> observer in observersCopy)
        [observer processCountryEvent:@(countryId.c_str())];
    }, [observers](CountryId const & countryId, storage::Progress const & progress)
    {
      MWMStorageProgress const snapshot{
          static_cast<uint64_t>(progress.m_mwmDownloaded), static_cast<uint64_t>(progress.m_mwmTotal),
          static_cast<uint64_t>(progress.m_twmDownloaded), static_cast<uint64_t>(progress.m_twmTotal)};
      NSHashTable * observersCopy = [observers copy];
      NSString * const identifier = @(countryId.c_str());
      for (id<MWMStorageObserver> observer in observersCopy)
      {
        if ([observer respondsToSelector:@selector(processCountry:progress:)])
          [observer processCountry:identifier progress:snapshot];
        else if ([observer respondsToSelector:@selector(processCountry:downloadedBytes:totalBytes:)])
        {
          auto const combined = progress.GetCombined();
          [observer processCountry:identifier downloadedBytes:combined.m_bytesDownloaded totalBytes:combined.m_bytesTotal];
        }
      }
    });
  }
  return self;
}

- (void)addObserver:(id<MWMStorageObserver>)observer
{
  [self.observers addObject:observer];
}

- (void)removeObserver:(id<MWMStorageObserver>)observer
{
  [self.observers removeObject:observer];
}

- (BOOL)downloadNode:(NSString *)countryId error:(NSError * __autoreleasing _Nullable *)error
{
  return [self downloadNode:countryId mapSource:organicmaps error:error];
}

- (BOOL)downloadNode:(NSString *)countryId mapSource:(MWMMapSource)mapSource error:(NSError * __autoreleasing _Nullable *)error
{
  auto & storage = GetFramework().GetStorage();
  auto const source = static_cast<MapSource>(mapSource);
  if (IsEnoughSpaceForDownload(storage.GetDownloadSize({countryId.UTF8String}, true /* withTerrain */, source)))
  {
    NSError * connectionError;
    if ([self checkConnection:&connectionError])
    {
      storage.DownloadNode(countryId.UTF8String, source);
      return YES;
    }
    else if (error)
    {
      *error = connectionError;
    }
  }
  else if (error)
  {
    *error = [NSError errorWithDomain:kStorageErrorDomain code:kStorageNotEnoughSpace userInfo:nil];
  }

  return NO;
}

- (uint64_t)downloadSizeForCountry:(NSString *)countryId
{
  return GetFramework().GetStorage().GetDownloadSize({countryId.UTF8String});
}

- (void)retryDownloadNode:(NSString *)countryId
{
  [self retryDownloadNode:countryId error:nil];
}

- (void)retryDownloadNode:(NSString *)countryId mapSource:(MWMMapSource)mapSource
{
  [self retryDownloadNode:countryId mapSource:mapSource error:nil];
}

- (BOOL)retryDownloadNode:(NSString *)countryId error:(NSError * __autoreleasing _Nullable *)error
{
  return [self retryDownloadNode:countryId source:std::nullopt error:error];
}

- (BOOL)retryDownloadNode:(NSString *)countryId mapSource:(MWMMapSource)mapSource error:(NSError * __autoreleasing _Nullable *)error
{
  return [self retryDownloadNode:countryId source:static_cast<MapSource>(mapSource) error:error];
}

- (BOOL)retryDownloadNode:(NSString *)countryId source:(std::optional<MapSource>)source error:(NSError * __autoreleasing _Nullable *)error
{
  auto & storage = GetFramework().GetStorage();
  CountryId const id = countryId.UTF8String;
  NodeAttrs attrs;
  storage.GetNodeAttrs(id, attrs, source);
  NodeStatuses statuses;
  storage.GetNodeStatuses(id, statuses);
  if (statuses.m_status != NodeStatus::Error || attrs.m_downloadSize == 0)
    return YES;

  if (!IsEnoughSpaceForDownload(attrs.m_downloadSize))
  {
    if (error)
      *error = [NSError errorWithDomain:kStorageErrorDomain code:kStorageNotEnoughSpace userInfo:nil];
    return NO;
  }

  if (![self checkConnection:error])
    return NO;

  storage.RetryDownloadNode(id, source);
  return YES;
}

- (BOOL)updateNode:(NSString *)countryId error:(NSError * __autoreleasing _Nullable *)error
{
  return [self updateNode:countryId source:std::nullopt error:error];
}

- (BOOL)updateNode:(NSString *)countryId mapSource:(MWMMapSource)mapSource error:(NSError * __autoreleasing _Nullable *)error
{
  return [self updateNode:countryId source:static_cast<MapSource>(mapSource) error:error];
}

- (BOOL)updateNode:(NSString *)countryId source:(std::optional<MapSource>)source error:(NSError * __autoreleasing _Nullable *)error
{
  if (IsEnoughSpaceForUpdate(countryId.UTF8String, GetFramework().GetStorage()))
  {
    NSError * connectionError;
    if ([self checkConnection:&connectionError])
    {
      GetFramework().GetStorage().UpdateNode(countryId.UTF8String, source);
      return YES;
    }
    else if (error)
    {
      *error = connectionError;
    }
  }
  else if (error)
  {
    *error = [NSError errorWithDomain:kStorageErrorDomain code:kStorageNotEnoughSpace userInfo:nil];
  }

  return NO;
}

- (BOOL)deleteNode:(NSString *)countryId
    ignoreUnsavedEdits:(BOOL)force
                 error:(NSError * __autoreleasing _Nullable *)error
{
  auto & f = GetFramework();
  if (f.GetRoutingManager().IsRoutingActive())
  {
    if (error)
      *error = [NSError errorWithDomain:kStorageErrorDomain code:kStorageRoutingActive userInfo:nil];
    return NO;
  }

  if (!force && f.HasUnsavedEdits(countryId.UTF8String))
  {
    if (error)
      *error = [NSError errorWithDomain:kStorageErrorDomain code:kStorageHaveUnsavedEdits userInfo:nil];
  }
  else
  {
    f.GetStorage().DeleteNode(countryId.UTF8String);
    return YES;
  }

  return NO;
}

- (void)cancelDownloadNode:(NSString *)countryId
{
  GetFramework().GetStorage().CancelDownloadNode(countryId.UTF8String);
}

- (void)showNode:(NSString *)countryId
{
  GetFramework().ShowNode(countryId.UTF8String);
}

- (BOOL)downloadMaps:(NSArray<NSString *> *)countryIds error:(NSError * __autoreleasing _Nullable *)error
{
  auto & s = GetFramework().GetStorage();

  CountriesVec countries;
  countries.reserve(countryIds.count);
  for (NSString * countryId in countryIds)
    countries.emplace_back(countryId.UTF8String);

  if (storage::IsEnoughSpaceForDownload(s.GetDownloadSize(countries, false /* withTerrain */)))
  {
    NSError * connectionError;
    if ([self checkConnection:&connectionError])
    {
      for (NSString * countryId in countryIds)
        s.DownloadNode(countryId.UTF8String, false /* isUpdate */, false /* withTerrain */);
      return YES;
    }
    else if (error)
    {
      *error = connectionError;
    }
  }
  else if (error)
  {
    *error = [NSError errorWithDomain:kStorageErrorDomain code:kStorageNotEnoughSpace userInfo:nil];
  }

  return NO;
}

- (BOOL)downloadNodes:(NSArray<NSString *> *)countryIds
          mapSources:(NSArray<NSNumber *> *)mapSources
               error:(NSError * __autoreleasing _Nullable *)error
{
  auto & storage = GetFramework().GetStorage();
  CountriesVec regions;
  CountriesVec standard;
  CountriesVec pro;
  for (NSUInteger index = 0; index < countryIds.count; ++index)
  {
    auto const * id = countryIds[index].UTF8String;
    regions.emplace_back(id);
    bool const isPro = index < mapSources.count && mapSources[index].unsignedCharValue == hikingbookProMaps;
    (isPro ? pro : standard).emplace_back(id);
  }

  auto const size = storage.GetDownloadSize(standard, false /* withTerrain */, MapSource::Organicmaps) +
                    storage.GetDownloadSize(pro, false /* withTerrain */, MapSource::HikingbookProMaps) +
                    storage.GetTerrainDownloadSize(regions, false /* includePro */) +
                    storage.GetProTerrainDownloadSize(pro);
  if (!IsEnoughSpaceForDownload(size))
  {
    if (error)
      *error = [NSError errorWithDomain:kStorageErrorDomain code:kStorageNotEnoughSpace userInfo:nil];
    return NO;
  }
  if (![self checkConnection:error])
    return NO;

  for (NSUInteger index = 0; index < regions.size(); ++index)
  {
    bool const isPro = index < mapSources.count && mapSources[index].unsignedCharValue == hikingbookProMaps;
    storage.DownloadNode(regions[index], isPro ? MapSource::HikingbookProMaps : MapSource::Organicmaps);
  }
  return YES;
}

- (BOOL)checkConnection:(NSError * __autoreleasing *)error
{
  switch (Platform::ConnectionStatus())
  {
  case Platform::EConnectionType::CONNECTION_NONE:
    if (error)
      *error = [NSError errorWithDomain:kStorageErrorDomain code:kStorageNoConnection userInfo:nil];
    return NO;
    break;
  case Platform::EConnectionType::CONNECTION_WIFI:
    if (error)
      *error = nil;
    return YES;
    break;
  case Platform::EConnectionType::CONNECTION_WWAN:
  {
    if (!GetFramework().GetDownloadingPolicy().IsCellularDownloadEnabled())
    {
      if (error)
        *error = [NSError errorWithDomain:kStorageErrorDomain code:kStorageCellularForbidden userInfo:nil];
      return NO;
    }
    else
    {
      if (error)
        *error = nil;
      return YES;
    }
    break;
  }
  }
}

- (BOOL)haveDownloadedCountries
{
  return GetFramework().GetStorage().HaveDownloadedCountries();
}

- (BOOL)downloadInProgress
{
  return GetFramework().GetStorage().IsDownloadInProgress();
}

- (void)enableCellularDownload:(BOOL)enable
{
  GetFramework().GetDownloadingPolicy().EnableCellularDownload(enable);
}

#pragma mark - Attributes

- (NSArray<NSString *> *)allCountries
{
  NSString * rootId = @(GetFramework().GetStorage().GetRootId().c_str());
  return [self allCountriesWithParent:rootId];
}

- (NSArray<NSString *> *)allCountriesWithParent:(NSString *)countryId
{
  storage::CountriesVec downloadedChildren;
  storage::CountriesVec availableChildren;
  GetFramework().GetStorage().GetChildrenInGroups(countryId.UTF8String, downloadedChildren, availableChildren,
                                                  true /* keepAvailableChildren */);

  NSMutableArray * result = [NSMutableArray arrayWithCapacity:availableChildren.size()];
  for (auto const & cid : availableChildren)
    [result addObject:@(cid.c_str())];
  return [result copy];
}

- (NSArray<NSString *> *)downloadedCountries
{
  NSString * rootId = @(GetFramework().GetStorage().GetRootId().c_str());
  return [self downloadedCountriesWithParent:rootId];
}

- (NSArray<NSString *> *)downloadedCountriesWithParent:(NSString *)countryId
{
  storage::CountriesVec downloadedChildren;
  storage::CountriesVec availableChildren;
  GetFramework().GetStorage().GetChildrenInGroups(countryId.UTF8String, downloadedChildren, availableChildren);

  NSMutableArray * result = [NSMutableArray arrayWithCapacity:downloadedChildren.size()];
  for (auto const & cid : downloadedChildren)
    [result addObject:@(cid.c_str())];
  return [result copy];
}

- (MWMMapNodeAttributes *)attributesForCountry:(NSString *)countryId
{
  auto const & s = GetFramework().GetStorage();
  storage::NodeAttrs nodeAttrs;
  s.GetNodeAttrs(countryId.UTF8String, nodeAttrs);
  storage::CountriesVec children;
  s.GetChildren(countryId.UTF8String, children);
  BOOL isParentRoot = nodeAttrs.m_parentInfo.size() == 1 && nodeAttrs.m_parentInfo[0].m_id == s.GetRootId();
  return [[MWMMapNodeAttributes alloc] initWithCoreAttributes:nodeAttrs
                                                    countryId:countryId
                                                    hasParent:!isParentRoot
                                                  hasChildren:!children.empty()];
}

- (MWMMapNodeAttributes *)attributesForRoot
{
  return [self attributesForCountry:@(GetFramework().GetStorage().GetRootId().c_str())];
}

- (NSString *)getRootId
{
  return @(GetFramework().GetStorage().GetRootId().c_str());
}

- (NSString *)nameForCountry:(NSString *)countryId
{
  return @(GetFramework().GetStorage().GetNodeLocalName(countryId.UTF8String).c_str());
}

- (NSArray<NSString *> *)nearbyAvailableCountries:(CLLocationCoordinate2D)location mapSource:(MWMMapSource) mapSource
{
  auto & f = GetFramework();
  storage::CountriesVec closestCoutryIds;
  f.GetCountryInfoGetter().GetRegionsCountryId(mercator::FromLatLon(location.latitude, location.longitude),
                                               closestCoutryIds);
  NSMutableArray * nearbyAvailableCountries = [NSMutableArray array];
  for (auto const & countryId : closestCoutryIds)
  {
      MapSource source = MapSource::Organicmaps;
      if (mapSource == hikingbookProMaps) {
          source = MapSource::HikingbookProMaps;
      }
      storage::NodeStatuses nodeStatuses;
      f.GetStorage().GetNodeStatuses(countryId, source, nodeStatuses);
      if (nodeStatuses.m_status != storage::NodeStatus::OnDisk) {
          [nearbyAvailableCountries addObject:@(countryId.c_str())];
      }
  }

  return nearbyAvailableCountries.count > 0 ? [nearbyAvailableCountries copy] : nil;
}

- (NSArray<NSString *> *)nearbyAvailableCountries:(CLLocationCoordinate2D)location
{
  auto & f = GetFramework();
  storage::CountriesVec closestCoutryIds;
  f.GetCountryInfoGetter().GetRegionsCountryId(mercator::FromLatLon(location.latitude, location.longitude),
                                               closestCoutryIds);
  NSMutableArray * nearmeCountries = [NSMutableArray array];
  // An up-to-date map without terrain is not offered again.
  for (auto const & countryId : closestCoutryIds)
    if (!f.GetStorage().HasLatestVersion(countryId))
      [nearmeCountries addObject:@(countryId.c_str())];

  return nearmeCountries.count > 0 ? [nearmeCountries copy] : nil;
}

- (nullable NSString *)countryForViewportCenter
{
  auto & f = GetFramework();
  auto const country = f.GetCountryInfoGetter().GetRegionCountryId(f.GetViewportCenter());
  if (!IsCountryIdValid(country))
    return nil;
  return [NSString stringWithCString:country.c_str() encoding:NSUTF8StringEncoding];
}

- (MWMMapUpdateInfo *)updateInfoWithParent:(nullable NSString *)countryId
{
  auto const & storage = GetFramework().GetStorage();
  Storage::UpdateInfo info;
  storage.GetUpdateInfo(countryId.length > 0 ? CountryId(countryId.UTF8String) : storage.GetRootId(), info);
  return [[MWMMapUpdateInfo alloc] initWithUpdateInfo:info];
}

@end
