// This file is modified by Zheng-Xiang Ke on 2021.
#import "MWMMapDownloadDialog.h"
#import <SafariServices/SafariServices.h>
#import "CLLocation+Mercator.h"
#import "MWMCircularProgress.h"
#import "MWMStorage+UI.h"
#import "MapViewController.h"
#import "Hikingbook-Swift-Header.h"
#import "MWMMapDownloadDialogDelegate.h"
#import "Masonry/Masonry.h"

#include <CoreApi/Framework.h>

#include "storage/country_info_getter.hpp"

#include "platform/downloader_defines.hpp"
#include "platform/local_country_file_utils.hpp"
#include "platform/network_policy.hpp"
#include "platform/preferred_languages.hpp"

#include "base/assert.hpp"

namespace
{

BOOL canAutoDownload(storage::CountryId const & countryId)
{
  if (![MWMSettings autoDownloadEnabled])
    return NO;
  if (GetPlatform().ConnectionStatus() != Platform::EConnectionType::CONNECTION_WIFI)
    return NO;
  CLLocation * lastLocation = [MWMLocationManager lastLocation];
  if (!lastLocation)
    return NO;
  auto const & countryInfoGetter = GetFramework().GetCountryInfoGetter();
  if (countryId != countryInfoGetter.GetRegionCountryId(lastLocation.mercator))
    return NO;
  return YES;
}

BOOL isDownloading(storage::NodeStatus status)
{
  return status == storage::NodeStatus::Downloading || status == storage::NodeStatus::Applying ||
         status == storage::NodeStatus::InQueue;
}
}  // namespace

using namespace storage;

@interface MWMMapDownloadDialog () <MWMStorageObserver, MWMCircularProgressProtocol>
@property(strong, nonatomic) IBOutlet UILabel * parentNode;
@property(strong, nonatomic) IBOutlet UILabel * node;
@property(strong, nonatomic) IBOutlet UILabel * nodeSize;
@property(strong, nonatomic) IBOutlet NSLayoutConstraint * nodeTopOffset;
//@property(strong, nonatomic) IBOutlet UIButton * downloadButton;
//@property(strong, nonatomic) IBOutlet UIView * progressWrapper;
@property (weak, nonatomic) IBOutlet UIStackView *mapInfoStackView;
@property (weak, nonatomic) IBOutlet UILabel *mapStyleLabel;

@property(weak, nonatomic) MapViewController * controller;
@property(nonatomic) MWMCircularProgress * progress;
@property(nonatomic) NSMutableArray<NSDate *> * skipDownloadTimes;
@property(nonatomic) BOOL isAutoDownloadCancelled;
@property(nonatomic) BOOL isMinimized;

@end

@implementation MWMMapDownloadDialog
{
  CountryId m_countryId;
  CountryId m_autoDownloadCountryId;
}

+ (instancetype)dialogForController:(MapViewController *)controller
{
  MWMMapDownloadDialog * dialog = [NSBundle.mainBundle loadNibNamed:[self className] owner:nil options:nil].firstObject;
  dialog.controller = controller;
  return dialog;
}

- (void)configDialog
{
    UITraitCollection *currentTraitCollection = self.traitCollection;
            if (currentTraitCollection.userInterfaceStyle == UIUserInterfaceStyleDark) {
                NSLog(@"Dark Mode is active.");
                // Apply dark mode specific styles
            } else {
                NSLog(@"Light Mode is active.");
                // Apply light mode specific styles
            }
    
  auto & f = GetFramework();
  auto const & s = f.GetStorage();
  auto const & p = f.GetDownloadingPolicy();

  NodeAttrs nodeAttrs;
  s.GetNodeAttrs(m_countryId, nodeAttrs);

  BOOL const downloading = isDownloading(nodeAttrs.m_status) ||
                           isDownloading(nodeAttrs.m_hikingbookProMapStatus);
  [self updateMinimized:downloading];
  if (downloading)
  {
    [self removeFromSuperview];
    return;
  }

  if (!nodeAttrs.m_present && ![MWMRouter isRoutingActive])
  {
    BOOL const isMultiParent = nodeAttrs.m_parentInfo.size() > 1;
    BOOL const noParrent = (nodeAttrs.m_parentInfo[0].m_id == s.GetRootId());
    BOOL const hideParent = (noParrent || isMultiParent);
    self.parentNode.hidden = hideParent;
    self.parentNode.font = [UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline];
    self.parentNode.adjustsFontForContentSizeCategory = YES;
    self.nodeTopOffset.priority = hideParent ? UILayoutPriorityDefaultHigh : UILayoutPriorityDefaultLow;
    if (!hideParent)
    {
      self.parentNode.text = @(nodeAttrs.m_topmostParentInfo[0].m_localName.c_str());
      self.parentNode.textColor = [UIColor textBodyTertiary];
    }
    self.node.text = @(nodeAttrs.m_nodeLocalName.c_str());
    self.node.font = [UIFont preferredFontForTextStyle:UIFontTextStyleTitle2];
    self.node.adjustsFontForContentSizeCategory = YES;
    self.node.textColor = [UIColor textBody];
//    self.nodeSize.hidden = NO;
//    self.nodeSize.textColor = [UIColor blackSecondaryText];
//    self.nodeSize.text = formattedSize(nodeAttrs.m_mwmSize);
//    self.nodeSize.font = UIFont.medium14.dynamic.monospaced;

    // nodeSize label should be hidden when presenting map size
    [self hideMapInfoStackView:YES];

    // Modified by Zheng-Xiang Ke
    NSString *countryID = @(m_countryId.c_str());
    NodeStatus status = nodeAttrs.m_status;
    MWMMapSource mapSource = [self mapSourceForCountry:countryID];
	if (mapSource == hikingbookProMaps) {
        status = nodeAttrs.m_hikingbookProMapStatus;
    }
    switch (status)
    {
    case NodeStatus::NotDownloaded:
    case NodeStatus::Partly:
    {
      MapViewController * controller = self.controller;
      BOOL const isMapVisible = [controller.navigationController.topViewController isEqual:controller];
	  BOOL shouldDownloadMap = YES;
      if ([self.delegate respondsToSelector:@selector(downloadDialog:shouldDownloadMap:)]) {
         shouldDownloadMap = [self.delegate downloadDialog:self shouldDownloadMap:countryID];
      }
      if (isMapVisible && !self.isAutoDownloadCancelled && canAutoDownload(m_countryId) && shouldDownloadMap)
      {
        m_autoDownloadCountryId = m_countryId;
        [[MWMStorage sharedStorage] downloadNode:countryID mapSource:mapSource onSuccess:^{ [self showInQueue]; }];
      }
      else
      {
        m_autoDownloadCountryId = kInvalidCountryId;
        [self showDownloadRequest];
      }
//      [[MWMCarPlayService shared] showNoMapAlert];
      break;
    }
    case NodeStatus::Downloading:
    case NodeStatus::Applying:
    case NodeStatus::InQueue: [self showInQueue]; break;
    case NodeStatus::Undefined:
    case NodeStatus::Error:
    {
      NodeStatuses statuses;
      s.GetNodeStatuses(m_countryId, static_cast<MapSource>(mapSource), statuses);
      if (p.IsAutoRetryDownloadFailed())
        [self showError:statuses.m_error];
      else
        [self showInQueue];
      break;
    }
    case NodeStatus::OnDisk:
    case NodeStatus::OnDiskOutOfDate: [self removeFromSuperview]; break;
    }
  }
  else
  {
    [self removeFromSuperview];
  }

  if (self.superview)
    [self setNeedsLayout];
}

- (void)addToSuperview
{
  if (self.superview || self.isMinimized)
    return;
  MapViewController * controller = self.controller;
  [controller.view insertSubview:self aboveSubview:controller.controlsView];
  [[MWMStorage sharedStorage] addObserver:self];

  // Center dialog in the parent view.
  [self.centerXAnchor constraintEqualToAnchor:controller.view.centerXAnchor].active = YES;
  [self.centerYAnchor constraintEqualToAnchor:controller.view.centerYAnchor].active = YES;
}

- (void)removeFromSuperview
{
//  [[MWMCarPlayService shared] hideNoMapAlert];
  self.progress.state = MWMCircularProgressStateNormal;
  [[MWMStorage sharedStorage] removeObserver:self];
  [super removeFromSuperview];
}

- (void)showError:(NodeErrorCode)errorCode
{
  if (errorCode == NodeErrorCode::NoError)
    return;
  [self hideMapInfoStackView:NO];
  self.nodeSize.textColor = [UIColor redPrimary];
  self.nodeSize.text = L(@"country_status_download_failed");
  self.downloadButton.hidden = YES;
  self.progressWrapper.hidden = NO;
  self.progress.state = MWMCircularProgressStateFailed;
  [self addToSuperview];
  NSString * countryId = @(m_countryId.c_str());
  MWMMapSource const mapSource = [self mapSourceForCountry:countryId];
  auto const retryBlock = ^{
    [[MWMStorage sharedStorage] retryDownloadNodeWithAlerts:countryId mapSource:mapSource];
  };
  auto const cancelBlock = ^{ [[MWMStorage sharedStorage] cancelDownloadNode:countryId]; };
  id<MWMMapDownloadDialogDelegate> delegate = self.delegate;
  switch (errorCode)
  {
  case NodeErrorCode::NoError: break;
  case NodeErrorCode::UnknownError:
    if ([delegate respondsToSelector:@selector(downloadDialog:presentInternalErrorWithRetryBlock:cancelBlock:)])
      [delegate downloadDialog:self presentInternalErrorWithRetryBlock:retryBlock cancelBlock:cancelBlock];
    else
      [self.controller.alertController presentDownloaderInternalErrorAlertWithOkBlock:retryBlock cancelBlock:cancelBlock];
    break;
  case NodeErrorCode::OutOfMemFailed:
    if ([delegate respondsToSelector:@selector(downloadDialogPresentNotEnoughSpaceError:)])
      [delegate downloadDialogPresentNotEnoughSpaceError:self];
    else
      [self.controller.alertController presentDownloaderNotEnoughSpaceAlert];
    break;
  case NodeErrorCode::NoInetConnection:
    if ([delegate respondsToSelector:@selector(downloadDialog:presentNoConnectionErrorWithRetryBlock:cancelBlock:)])
      [delegate downloadDialog:self presentNoConnectionErrorWithRetryBlock:retryBlock cancelBlock:cancelBlock];
    else
      [self.controller.alertController presentDownloaderNoConnectionAlertWithOkBlock:retryBlock cancelBlock:cancelBlock];
    break;
  }
}

- (void)showDownloadRequest
{
  self.downloadButton.hidden = NO;
  self.progressWrapper.hidden = YES;
  [self addToSuperview];
    
    // Added by Zheng-Xiang Ke
    id<MWMMapDownloadDialogDelegate> delegate = self.delegate;
    if ([delegate respondsToSelector:@selector(downloadDialog:viewDidAppearWithIsDownloading:isInQueue:)]) {
      [delegate downloadDialog:self viewDidAppearWithIsDownloading:NO isInQueue:NO];
    }
}

- (void)showDownloading:(CGFloat)progress
{
  progress *= AppConstants.maxProgress;
  self.nodeSize.textColor = [UIColor blackSecondaryText];
  self.nodeSize.text = [NSString stringWithFormat:@"%@ %.2f%%", L(@"downloader_downloading"), progress * 100.f];
  self.downloadButton.hidden = YES;
  self.progressWrapper.hidden = NO;
  self.progress.progress = progress;
  [self addToSuperview];
}

- (void)showInQueue
{
  [self updateMinimized:YES];
  [self removeFromSuperview];
}

- (void)processViewportCountryEvent:(CountryId const &)countryId
{
  m_countryId = countryId;
  if (countryId == kInvalidCountryId)
  {
    [self updateMinimized:NO];
    [self removeFromSuperview];
  }
  else
    [self configDialog];
}


- (MWMMapSource) mapSourceForCountry:(NSString *)countryId {
    MWMMapSource mapSource = organicmaps;
    id<MWMMapDownloadDialogDelegate> delegate = self.delegate;
    if ([delegate respondsToSelector:@selector(downloadDialog:mapSourceForCountry:)]) {
        mapSource = [delegate downloadDialog:self mapSourceForCountry:countryId];
    }
    return mapSource;
}

- (NSString *) mapStyleString:(MWMMapSource)mapSource {
    NSString *text = @"";
    id<MWMMapDownloadDialogDelegate> delegate = self.delegate;
    if ([delegate respondsToSelector:@selector(downloadDialog:l10nMapSource:)]) {
        text = [delegate downloadDialog:self l10nMapSource:mapSource];
        
    }
    return text;
}

#pragma mark - MWMStorageObserver

- (void)processCountryEvent:(NSString *)countryId
{
  if (m_countryId != countryId.UTF8String)
    return;
  [self configDialog];
//  if (self.superview)
//    [self configDialog];
//  else
//    [self removeFromSuperview];
}

- (void)processCountry:(NSString *)countryId progress:(MWMStorageProgress)progress
{
  if (self.superview && m_countryId == countryId.UTF8String && progress.mwmTotal > 0)
    [self showDownloading:(CGFloat)progress.mwmDownloaded / progress.mwmTotal];
}



#pragma mark - MWMCircularProgressDelegate

- (void)progressButtonPressed:(nonnull MWMCircularProgress *)progress
{
  // Modified by Zheng-Xiang Ke
  NSString *countryID = @(m_countryId.c_str());
  MWMMapSource mapSource = [self mapSourceForCountry:countryID];
  if (progress.state == MWMCircularProgressStateFailed)
    [[MWMStorage sharedStorage] retryDownloadNodeWithAlerts:countryID mapSource:mapSource];
  else
  {
    if (m_autoDownloadCountryId == m_countryId)
      self.isAutoDownloadCancelled = YES;
      id<MWMMapDownloadDialogDelegate> delegate = self.delegate;
      if ([delegate respondsToSelector:@selector(downloadDialog:cancelDownload:mapSource:)]) {
          [delegate downloadDialog:self cancelDownload:countryID mapSource:mapSource];
      }
      else {
          [[MWMStorage sharedStorage] cancelDownloadNode:countryID];
      }
  }
}

#pragma mark - Actions

- (IBAction)downloadAction
{
    // Added by Zheng-Xiang Ke
    NSString *countryID = @(m_countryId.c_str());
    id<MWMMapDownloadDialogDelegate> delegate = self.delegate;
    if ([delegate respondsToSelector:@selector(downloadDialog:presentMapStyle:)]) {
        [delegate downloadDialog:self presentMapStyle:countryID];
    }
    else {
        [[MWMStorage sharedStorage] downloadNode:countryID mapSource:[self mapSourceForCountry:countryID]
                                       onSuccess:^{ [self showInQueue]; }];
    }
}

#pragma mark - Properties

- (MWMCircularProgress *)progress
{
  if (!_progress)
  {
    _progress = [MWMCircularProgress downloaderProgressForParentView:self.progressWrapper];
    _progress.delegate = self;
  }
  return _progress;
}

- (NSMutableArray<NSDate *> *)skipDownloadTimes
{
  if (!_skipDownloadTimes)
    _skipDownloadTimes = [@[] mutableCopy];
  return _skipDownloadTimes;
}

#pragma mark - Update UI
- (void)hideMapInfoStackView:(BOOL)isHidden {
    if (!isHidden) {
        MWMMapSource mapSource = [self mapSourceForCountry:@(m_countryId.c_str())];
        self.mapStyleLabel.text = [self mapStyleString:mapSource];
        self.mapStyleLabel.textColor = mapSource == organicmaps ? [UIColor textBody] : [UIColor proBlue];
    };
    
    CGFloat height = isHidden ? 0 : 50;
    self.mapInfoStackView.hidden = isHidden;
    [self.mapInfoStackView mas_remakeConstraints:^(MASConstraintMaker *make) {
        make.height.mas_equalTo(height);
    }];
}

- (NSString *)countryID {
    return @(m_countryId.c_str());
}

- (void) updateMinimized:(BOOL)isMinimized {
    self.isMinimized = isMinimized;
    
    id<MWMMapDownloadDialogDelegate> delegate = self.delegate;
    if ([delegate respondsToSelector:@selector(downloadDialog:isMinimized:)]) {
        [delegate downloadDialog:self isMinimized:isMinimized];
    }
}
@end
