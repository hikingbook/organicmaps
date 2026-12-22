// This file is updated for Hikingbook Pro Maps by Zheng-Xiang Ke on 2022.
#import "MWMAlertViewController.h"
#import "MWMStorage+UI.h"

@implementation MWMStorage (UI)

- (void)handleError:(NSError *)error
{
  if (error.code == kStorageNotEnoughSpace)
    [[MWMAlertViewController activeAlertController] presentNotEnoughSpaceAlert];
  else if (error.code == kStorageNoConnection)
    [[MWMAlertViewController activeAlertController] presentNoConnectionAlert];
  else if (error.code == kStorageRoutingActive)
    [[MWMAlertViewController activeAlertController] presentDeleteMapProhibitedAlert];
  else
    NSAssert(NO, @"Unknown error code");
}

- (void)downloadNode:(NSString *)countryId
{
  [self downloadNode:countryId onSuccess:nil];
}

- (void)downloadNode:(NSString *)countryId onSuccess:(MWMVoidBlock)success
{
  NSError * error;
  [self downloadNode:countryId error:&error];
  if (error)
  {
    if (error.code == kStorageCellularForbidden)
    {
      __weak __typeof(self) ws = self;
      [[MWMAlertViewController activeAlertController]
          presentNoWiFiAlertWithOkBlock:^{
            [self enableCellularDownload:YES];
            [ws downloadNode:countryId];
          }
                         andCancelBlock:nil];
    }
    else
    {
      [self handleError:error];
    }
    return;
  }
  if (success)
    success();
}

- (void)retryDownloadNodeWithAlerts:(NSString *)countryId
{
  NSError * error;
  if ([self retryDownloadNode:countryId error:&error])
    return;

  if (error.code != kStorageCellularForbidden)
  {
    [self handleError:error];
    return;
  }

  __weak __typeof(self) ws = self;
  [[MWMAlertViewController activeAlertController]
      presentNoWiFiAlertWithOkBlock:^{
        [ws enableCellularDownload:YES];
        [ws retryDownloadNodeWithAlerts:countryId];
      }
                     andCancelBlock:nil];
}

- (void)updateNode:(NSString *)countryId
{
  [self updateNode:countryId onCancel:nil];
}

- (void)updateNode:(NSString *)countryId onCancel:(MWMVoidBlock)cancel
{
  NSError * error;
  [self updateNode:countryId error:&error];
  if (error)
  {
    if (error.code == kStorageCellularForbidden)
    {
      __weak __typeof(self) ws = self;
      [[MWMAlertViewController activeAlertController]
          presentNoWiFiAlertWithOkBlock:^{
            [self enableCellularDownload:YES];
            [ws updateNode:countryId onCancel:cancel];
          }
                         andCancelBlock:cancel];
    }
    else
    {
      [self handleError:error];
      if (cancel)
        cancel();
    }
  }
}

- (void)retryDownloadNodeWithAlerts:(NSString *)countryId mapSource:(MWMMapSource)mapSource
{
  NSError * error;
  if ([self retryDownloadNode:countryId mapSource:mapSource error:&error])
    return;

  if (error.code != kStorageCellularForbidden)
  {
    [self handleError:error];
    return;
  }

  __weak __typeof(self) ws = self;
  [[MWMAlertViewController activeAlertController]
      presentNoWiFiAlertWithOkBlock:^{
        [ws enableCellularDownload:YES];
        [ws retryDownloadNodeWithAlerts:countryId mapSource:mapSource];
      }
                     andCancelBlock:nil];
}

- (void)downloadMaps:(NSArray<NSString *> *)countryIds onSuccess:(nullable MWMVoidBlock)success
{
  NSError * error;
  [self downloadMaps:countryIds error:&error];
  if (error)
  {
    if (error.code == kStorageCellularForbidden)
    {
      __weak __typeof(self) ws = self;
      [[MWMAlertViewController activeAlertController]
          presentNoWiFiAlertWithOkBlock:^{
            [self enableCellularDownload:YES];
            [ws downloadMaps:countryIds onSuccess:success];
          }
                         andCancelBlock:nil];
    }
    else
    {
      [self handleError:error];
    }
    return;
  }
  if (success)
    success();
}

- (void)downloadNode:(NSString *)countryId  mapSource:(MWMMapSource)mapSource
{
  [self downloadNode:countryId mapSource:mapSource onSuccess:nil];
}

- (void)downloadNode:(NSString *)countryId  mapSource:(MWMMapSource)mapSource onSuccess:(MWMVoidBlock)success
{
  NSError * error;
  [self downloadNode:countryId mapSource:mapSource error:&error];
  if (error)
  {
    if (error.code == kStorageCellularForbidden)
    {
      __weak __typeof(self) ws = self;
      [[MWMAlertViewController activeAlertController]
          presentNoWiFiAlertWithOkBlock:^{
            [self enableCellularDownload:YES];
            [ws downloadNode:countryId mapSource:mapSource];
          }
                         andCancelBlock:nil];
    }
    else
    {
      [self handleError:error];
    }
    return;
  }
  if (success)
    success();
}

- (void)updateNode:(NSString *)countryId mapSource:(MWMMapSource)mapSource
{
  [self updateNode:countryId mapSource:mapSource onCancel:nil];
}

- (void)updateNode:(NSString *)countryId  mapSource:(MWMMapSource)mapSource onCancel:(MWMVoidBlock)cancel
{
  NSError * error;
  [self updateNode:countryId mapSource:mapSource error:&error];
  if (error)
  {
    if (error.code == kStorageCellularForbidden)
    {
      __weak __typeof(self) ws = self;
      [[MWMAlertViewController activeAlertController]
          presentNoWiFiAlertWithOkBlock:^{
            [self enableCellularDownload:YES];
            [ws updateNode:countryId mapSource:mapSource onCancel:cancel];
          }
                         andCancelBlock:cancel];
    }
    else
    {
      [self handleError:error];
      if (cancel)
        cancel();
    }
  }
}

- (void)deleteNode:(NSString *)countryId
{
  [self deleteNode:countryId ignoreUnsavedEdits:NO];
}

- (void)deleteNode:(NSString *)countryId ignoreUnsavedEdits:(BOOL)force
{
  NSError * error;
  [self deleteNode:countryId ignoreUnsavedEdits:force error:&error];
  if (error)
  {
    __weak __typeof(self) ws = self;
    if (error.code == kStorageCellularForbidden)
    {
      [[MWMAlertViewController activeAlertController]
          presentNoWiFiAlertWithOkBlock:^{
            [self enableCellularDownload:YES];
            [ws deleteNode:countryId];
          }
                         andCancelBlock:nil];
    }
    else if (error.code == kStorageHaveUnsavedEdits)
    {
      [[MWMAlertViewController activeAlertController]
          presentUnsavedEditsAlertWithOkBlock:^{ [ws deleteNode:countryId ignoreUnsavedEdits:YES]; }];
    }
    else
    {
      [self handleError:error];
    }
  }
}

- (void)downloadNodes:(NSArray<NSString *> *)countryIds mapSources:(NSArray<NSNumber *> *)mapSources onSuccess:(nullable MWMVoidBlock)success
{
  NSError * error;
  [self downloadNodes:countryIds mapSources:mapSources error:&error];
  if (error)
  {
    if (error.code == kStorageCellularForbidden)
    {
      __weak __typeof(self) ws = self;
      [[MWMAlertViewController activeAlertController]
          presentNoWiFiAlertWithOkBlock:^{
            [self enableCellularDownload:YES];
            [ws downloadNodes:countryIds mapSources:mapSources onSuccess:success];
          }
                         andCancelBlock:nil];
    }
    else
    {
      [self handleError:error];
    }
    return;
  }
  if (success)
    success();
}

- (NSDictionary<NSString *, id> *)downloadNodeWithCountrID:(NSString *)countryId mapSource:(MWMMapSource)mapSource {
    NSError *error = nil;
    BOOL success = [self downloadNode:countryId mapSource:mapSource error:&error];
    
    return @{
        @"success": @(success),
        @"error": error ?: [NSNull null]
    };
}

- (NSDictionary<NSString *, id> *)downloadNodesWithCountryIDs:(NSArray<NSString *> *)countryIds mapSources:(NSArray<NSNumber *> *)mapSources {
    NSError *error = nil;
    BOOL success = [self downloadNodes:countryIds mapSources:mapSources error:&error];
    
    return @{
        @"success": @(success),
        @"error": error ?: [NSNull null]
    };
}

- (NSDictionary<NSString *, id> *)updateNodeWithCountryID:(NSString *)countryId mapSource:(MWMMapSource)mapSource {
    NSError *error = nil;
    BOOL success = [self updateNode:countryId mapSource:mapSource error:&error];
    
    return @{
        @"success": @(success),
        @"error": error ?: [NSNull null]
    };
}

- (NSDictionary<NSString *, id> *)updateNodesWithCountryIDs:(NSArray<NSString *> *)countryIds mapSources:(NSArray<NSNumber *> *)mapSources {
    NSUInteger index = 0;
    for (NSString * countryId in countryIds) {
        MWMMapSource mapSource = organicmaps;
        if (index < [mapSources count]) {
            mapSource = (MWMMapSource)mapSources[index].integerValue;
        }
        NSError *error = nil;
        BOOL success = [self updateNode:countryId mapSource:mapSource error:&error];
        if (!success || error != nil) {
            return @{
                @"success": @(success),
                @"error": error ?: [NSNull null]
            };
        }
        ++index;
    }
    
    return @{
        @"success": @(true),
        @"error": [NSNull null]
    };
}

@end
