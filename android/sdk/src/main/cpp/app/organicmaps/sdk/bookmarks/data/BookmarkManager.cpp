// This file is modified by Zheng-Xiang Ke on 2023.
#include "app/organicmaps/sdk/Framework.hpp"
#include "app/organicmaps/sdk/bookmarks/data/Bookmark.hpp"
#include "app/organicmaps/sdk/bookmarks/data/BookmarkCategory.hpp"
#include "app/organicmaps/sdk/bookmarks/data/MapObject.hpp"
#include "app/organicmaps/sdk/core/jni_helper.hpp"
#include "app/organicmaps/sdk/util/Distance.hpp"

#include "kml/type_utils.hpp"

#include "map/bookmark.hpp"
#include "map/bookmark_helpers.hpp"
#include "map/place_page_info.hpp"

#include "drape_frontend/visual_params.hpp"

#include "coding/zip_creator.hpp"

#include "platform/localization.hpp"
#include "platform/preferred_languages.hpp"

#include "base/macros.hpp"
#include "base/string_utils.hpp"

#include "geometry/circle_on_earth.hpp"

#include <functional>
#include <limits>
#include <string>
#include <utility>

namespace
{
constexpr double kTrackLineBorderWidth = 3.0;

jclass g_bookmarkManagerClass;
jfieldID g_bookmarkManagerInstanceField;
jmethodID g_onBookmarksChangedMethod;
jmethodID g_onBookmarksLoadingStartedMethod;
jmethodID g_onBookmarksLoadingFinishedMethod;
jmethodID g_onBookmarksFileLoadedMethod;
jmethodID g_onPreparedFileForSharingMethod;
jmethodID g_onElevationActivePointChangedMethod;
jmethodID g_onElevationCurrentPositionChangedMethod;

jclass g_sortedBlockClass;
jmethodID g_sortedBlockConstructor;
jclass g_longClass;
jmethodID g_longConstructor;
jmethodID g_onBookmarksSortingCompleted;
jmethodID g_onBookmarksSortingCancelled;
jmethodID g_bookmarkInfoConstructor;
jclass g_bookmarkInfoClass;

void PrepareClassRefs(JNIEnv * env)
{
  if (g_bookmarkManagerClass)
    return;

  g_bookmarkManagerClass = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/bookmarks/data/BookmarkManager");
  g_bookmarkManagerInstanceField = jni::GetStaticFieldID(env, g_bookmarkManagerClass, "INSTANCE",
                                                         "Lapp/organicmaps/sdk/bookmarks/data/BookmarkManager;");

  jobject bookmarkManagerInstance = env->GetStaticObjectField(g_bookmarkManagerClass, g_bookmarkManagerInstanceField);
  g_onBookmarksChangedMethod = jni::GetMethodID(env, bookmarkManagerInstance, "onBookmarksChanged", "()V");
  g_onBookmarksLoadingStartedMethod =
      jni::GetMethodID(env, bookmarkManagerInstance, "onBookmarksLoadingStarted", "()V");
  g_onBookmarksLoadingFinishedMethod =
      jni::GetMethodID(env, bookmarkManagerInstance, "onBookmarksLoadingFinished", "()V");
  g_onBookmarksFileLoadedMethod =
      jni::GetMethodID(env, bookmarkManagerInstance, "onBookmarksFileLoaded", "(ZLjava/lang/String;Z)V");
  g_onPreparedFileForSharingMethod = jni::GetMethodID(env, bookmarkManagerInstance, "onPreparedFileForSharing",
                                                      "(Lapp/organicmaps/sdk/bookmarks/data/BookmarkSharingResult;)V");

  g_longClass = jni::GetGlobalClassRef(env, "java/lang/Long");
  g_longConstructor = jni::GetConstructorID(env, g_longClass, "(J)V");
  g_sortedBlockClass = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/bookmarks/data/SortedBlock");
  g_sortedBlockConstructor =
      jni::GetConstructorID(env, g_sortedBlockClass, "(Ljava/lang/String;[Ljava/lang/Long;[Ljava/lang/Long;)V");

  g_onBookmarksSortingCompleted = jni::GetMethodID(env, bookmarkManagerInstance, "onBookmarksSortingCompleted",
                                                   "([Lapp/organicmaps/sdk/bookmarks/data/SortedBlock;J)V");
  g_onBookmarksSortingCancelled = jni::GetMethodID(env, bookmarkManagerInstance, "onBookmarksSortingCancelled", "(J)V");
  g_bookmarkInfoClass = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/bookmarks/data/BookmarkInfo");
  g_bookmarkInfoConstructor = jni::GetConstructorID(env, g_bookmarkInfoClass,
                                                    "("
                                                    "J"                   // categoryId
                                                    "J"                   // bookmarkId
                                                    "Ljava/lang/String;"  // title
                                                    "Ljava/lang/String;"  // description
                                                    "Ljava/lang/String;"  // featureType
                                                    "I"                   // color
                                                    "I"                   // iconType
                                                    "Lapp/organicmaps/sdk/bookmarks/data/ParcelablePointD;"  // coords
                                                    "D"                                                      // scale
                                                    "Ljava/lang/String;"                                     // address
                                                    ")V");

  g_onElevationCurrentPositionChangedMethod =
      jni::GetMethodID(env, bookmarkManagerInstance, "onElevationCurrentPositionChanged", "(JD)V");
  g_onElevationActivePointChangedMethod =
      jni::GetMethodID(env, bookmarkManagerInstance, "onElevationActivePointChanged", "(JD)V");
}

void OnElevationCurPositionChanged(JNIEnv * env, kml::TrackId trackId, double distance)
{
  ASSERT(g_bookmarkManagerClass, ());
  jobject bookmarkManagerInstance = env->GetStaticObjectField(g_bookmarkManagerClass, g_bookmarkManagerInstanceField);
  env->CallVoidMethod(bookmarkManagerInstance, g_onElevationCurrentPositionChangedMethod, static_cast<jlong>(trackId),
                      static_cast<jdouble>(distance));
  jni::HandleJavaException(env);
}

void OnElevationActivePointChanged(JNIEnv * env, kml::TrackId trackId, double distance)
{
  ASSERT(g_bookmarkManagerClass, ());
  jobject bookmarkManagerInstance = env->GetStaticObjectField(g_bookmarkManagerClass, g_bookmarkManagerInstanceField);
  env->CallVoidMethod(bookmarkManagerInstance, g_onElevationActivePointChangedMethod, static_cast<jlong>(trackId),
                      static_cast<jdouble>(distance));
  jni::HandleJavaException(env);
}

void OnBookmarksChanged(JNIEnv * env)
{
  ASSERT(g_bookmarkManagerClass, ());
  jobject bookmarkManagerInstance = env->GetStaticObjectField(g_bookmarkManagerClass, g_bookmarkManagerInstanceField);
  env->CallVoidMethod(bookmarkManagerInstance, g_onBookmarksChangedMethod);
  jni::HandleJavaException(env);
}

void OnAsyncLoadingStarted(JNIEnv * env)
{
  ASSERT(g_bookmarkManagerClass, ());
  jobject bookmarkManagerInstance = env->GetStaticObjectField(g_bookmarkManagerClass, g_bookmarkManagerInstanceField);
  env->CallVoidMethod(bookmarkManagerInstance, g_onBookmarksLoadingStartedMethod);
  jni::HandleJavaException(env);
}

void OnAsyncLoadingFinished(JNIEnv * env)
{
  ASSERT(g_bookmarkManagerClass, ());
  jobject bookmarkManagerInstance = env->GetStaticObjectField(g_bookmarkManagerClass, g_bookmarkManagerInstanceField);
  env->CallVoidMethod(bookmarkManagerInstance, g_onBookmarksLoadingFinishedMethod);
  jni::HandleJavaException(env);
}

void OnAsyncLoadingFileSuccess(JNIEnv * env, std::string const & fileName, bool isTemporaryFile)
{
  ASSERT(g_bookmarkManagerClass, ());
  jobject bookmarkManagerInstance = env->GetStaticObjectField(g_bookmarkManagerClass, g_bookmarkManagerInstanceField);
  jni::TScopedLocalRef jFileName(env, jni::ToJavaString(env, fileName));
  env->CallVoidMethod(bookmarkManagerInstance, g_onBookmarksFileLoadedMethod, true /* success */, jFileName.get(),
                      isTemporaryFile);
  jni::HandleJavaException(env);
}

void OnAsyncLoadingFileError(JNIEnv * env, std::string const & fileName, bool isTemporaryFile)
{
  ASSERT(g_bookmarkManagerClass, ());
  jobject bookmarkManagerInstance = env->GetStaticObjectField(g_bookmarkManagerClass, g_bookmarkManagerInstanceField);
  jni::TScopedLocalRef jFileName(env, jni::ToJavaString(env, fileName));
  env->CallVoidMethod(bookmarkManagerInstance, g_onBookmarksFileLoadedMethod, false /* success */, jFileName.get(),
                      isTemporaryFile);
  jni::HandleJavaException(env);
}

void OnPreparedFileForSharing(JNIEnv * env, BookmarkManager::SharingResult const & result)
{
  static jclass const classBookmarkSharingResult =
      jni::GetGlobalClassRef(env, "app/organicmaps/sdk/bookmarks/data/BookmarkSharingResult");
  // BookmarkSharingResult(long[] categoriesIds, @Code int code, @NonNull String sharingPath, @NonNull String mimeType,
  // @NonNull String errorString)
  static jmethodID const ctorBookmarkSharingResult = jni::GetConstructorID(
      env, classBookmarkSharingResult, "([JILjava/lang/String;Ljava/lang/String;Ljava/lang/String;)V");

  jni::TScopedLocalLongArrayRef const categoriesIds(env, jni::ToJavaLongArray(env, result.m_categoriesIds));
  jni::TScopedLocalRef const sharingPath(env, jni::ToJavaString(env, result.m_sharingPath));
  jni::TScopedLocalRef const mimeType(env, jni::ToJavaString(env, result.m_mimeType));
  jni::TScopedLocalRef const errorString(env, jni::ToJavaString(env, result.m_errorString));

  jni::TScopedLocalRef const sharingResult(
      env, env->NewObject(classBookmarkSharingResult, ctorBookmarkSharingResult, categoriesIds.get(),
                          static_cast<jint>(result.m_code), sharingPath.get(), mimeType.get(), errorString.get()));

  ASSERT(g_bookmarkManagerClass, ());
  jobject bookmarkManagerInstance = env->GetStaticObjectField(g_bookmarkManagerClass, g_bookmarkManagerInstanceField);
  env->CallVoidMethod(bookmarkManagerInstance, g_onPreparedFileForSharingMethod, sharingResult.get());
  jni::HandleJavaException(env);
}

void OnCategorySortingResults(JNIEnv * env, long long timestamp,
                              BookmarkManager::SortedBlocksCollection && sortedBlocks,
                              BookmarkManager::SortParams::Status status)
{
  ASSERT(g_bookmarkManagerClass, ());
  ASSERT(g_sortedBlockClass, ());
  ASSERT(g_sortedBlockConstructor, ());

  jobject bookmarkManagerInstance = env->GetStaticObjectField(g_bookmarkManagerClass, g_bookmarkManagerInstanceField);

  if (status == BookmarkManager::SortParams::Status::Cancelled)
  {
    env->CallVoidMethod(bookmarkManagerInstance, g_onBookmarksSortingCancelled, static_cast<jlong>(timestamp));
    jni::HandleJavaException(env);
    return;
  }

  jni::TScopedLocalObjectArrayRef blocksRef(
      env, jni::ToJavaArray(env, g_sortedBlockClass, sortedBlocks,
                            [](JNIEnv * env, BookmarkManager::SortedBlock const & block)
  {
    jni::TScopedLocalRef blockNameRef(env, jni::ToJavaString(env, block.m_blockName));

    jni::TScopedLocalObjectArrayRef marksRef(
        env, jni::ToJavaArray(env, g_longClass, block.m_markIds, [](JNIEnv * env, kml::MarkId const & markId)
    { return env->NewObject(g_longClass, g_longConstructor, static_cast<jlong>(markId)); }));

    jni::TScopedLocalObjectArrayRef tracksRef(
        env, jni::ToJavaArray(env, g_longClass, block.m_trackIds, [](JNIEnv * env, kml::TrackId const & trackId)
    { return env->NewObject(g_longClass, g_longConstructor, static_cast<jlong>(trackId)); }));

    return env->NewObject(g_sortedBlockClass, g_sortedBlockConstructor, blockNameRef.get(), marksRef.get(),
                          tracksRef.get());
  }));
  env->CallVoidMethod(bookmarkManagerInstance, g_onBookmarksSortingCompleted, blocksRef.get(),
                      static_cast<jlong>(timestamp));
  jni::HandleJavaException(env);
}

}  // namespace

extern "C"
{
JNIEXPORT void Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeShowBookmarkOnMap(JNIEnv *, jobject,
                                                                                               jlong bmkId)
{
  frm()->ShowBookmark(static_cast<kml::MarkId>(bmkId));
}

JNIEXPORT void JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeShowBookmarkCategoryOnMap(JNIEnv *, jobject, jlong catId)
{
  frm()->ShowBookmarkCategory(static_cast<kml::MarkGroupId>(catId), true /* animated */);
}

JNIEXPORT void Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeLoadBookmarks(JNIEnv * env, jclass)
{
  using namespace std::placeholders;

  PrepareClassRefs(env);
  BookmarkManager::AsyncLoadingCallbacks callbacks;
  callbacks.m_onStarted = std::bind(&OnAsyncLoadingStarted, env);
  callbacks.m_onFinished = std::bind(&OnAsyncLoadingFinished, env);
  callbacks.m_onFileSuccess = std::bind(&OnAsyncLoadingFileSuccess, env, _1, _2);
  callbacks.m_onFileError = std::bind(&OnAsyncLoadingFileError, env, _1, _2);
  frm()->GetBookmarkManager().SetAsyncLoadingCallbacks(std::move(callbacks));

  frm()->GetBookmarkManager().SetBookmarksChangedCallback(std::bind(&OnBookmarksChanged, env));

  frm()->LoadBookmarks();
}

JNIEXPORT jlong Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeCreateCategory(JNIEnv * env, jobject,
                                                                                             jstring name)
{
  auto const categoryId = frm()->GetBookmarkManager().CreateBookmarkCategory(jni::ToNativeString(env, name));
  frm()->GetBookmarkManager().SetLastEditedBmCategory(categoryId);
  return static_cast<jlong>(categoryId);
}

JNIEXPORT jboolean Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeDeleteCategory(JNIEnv *, jobject,
                                                                                                jlong catId)
{
  auto const categoryId = static_cast<kml::MarkGroupId>(catId);
  // `permanently` should be set to false when the Recently Deleted Lists feature be implemented
  return static_cast<jboolean>(
      frm()->GetBookmarkManager().GetEditSession().DeleteBmCategory(categoryId, true /* permanently */));
}

JNIEXPORT void Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeDeleteBookmark(JNIEnv *, jobject,
                                                                                            jlong bmkId)
{
  frm()->GetBookmarkManager().GetEditSession().DeleteBookmark(static_cast<kml::MarkId>(bmkId));
}

JNIEXPORT void Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeDeleteTrack(JNIEnv *, jobject, jlong trkId)
{
  // Routed through Framework so a Place Page showing this track is closed before deletion.
  frm()->DeleteTrack(static_cast<kml::TrackId>(trkId));
}

JNIEXPORT jboolean Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeHasTrack(JNIEnv *, jclass,
                                                                                          jlong trackId)
{
  return static_cast<jboolean>(frm()->GetBookmarkManager().HasTrack(static_cast<kml::TrackId>(trackId)));
}

// The batch operations themselves live in the core, where any platform can reach them: see
// BookmarkManager::EditSession and Framework::DeleteBookmarksAndTracks.
JNIEXPORT void Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeDeleteBookmarksAndTracks(
    JNIEnv * env, jclass, jlongArray jBookmarkIds, jlongArray jTrackIds)
{
  frm()->DeleteBookmarksAndTracks(jni::ToNativeLongVector<kml::MarkIdCollection>(env, jBookmarkIds),
                                  jni::ToNativeLongVector<kml::TrackIdCollection>(env, jTrackIds));
}

JNIEXPORT void Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeMoveBookmarksAndTracks(
    JNIEnv * env, jclass, jlongArray jBookmarkIds, jlongArray jTrackIds, jlong newCatId)
{
  frm()->GetBookmarkManager().GetEditSession().MoveBookmarksAndTracks(
      jni::ToNativeLongVector<kml::MarkIdCollection>(env, jBookmarkIds),
      jni::ToNativeLongVector<kml::TrackIdCollection>(env, jTrackIds), static_cast<kml::MarkGroupId>(newCatId));
}

JNIEXPORT void Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeChangeBookmarksAndTracksColor(
    JNIEnv * env, jclass, jlongArray jBookmarkIds, jlongArray jTrackIds, jint color)
{
  frm()->GetBookmarkManager().GetEditSession().SetBookmarksAndTracksColor(
      jni::ToNativeLongVector<kml::MarkIdCollection>(env, jBookmarkIds),
      jni::ToNativeLongVector<kml::TrackIdCollection>(env, jTrackIds),
      dp::Color::FromARGB(static_cast<uint32_t>(color)));
}

JNIEXPORT jobject Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeAddBookmarkToLastEditedCategory(
    JNIEnv * env, jobject, double lat, double lon)
{
  if (!frm()->HasPlacePageInfo())
    return nullptr;

  BookmarkManager & bmMng = frm()->GetBookmarkManager();

  place_page::Info const & info = g_framework->GetPlacePageInfo();

  auto bmData = info.MakeBookmarkData();
  bmData.m_point = mercator::FromLatLon(lat, lon);
  auto const lastEditedCategory = frm()->LastEditedBMCategory();
  bmData.m_color = frm()->LastEditedBMColor();

  auto const * createdBookmark = bmMng.GetEditSession().CreateBookmark(std::move(bmData), lastEditedCategory);

  auto buildInfo = info.GetBuildInfo();
  buildInfo.m_match = place_page::BuildInfo::Match::Everything;
  buildInfo.m_userMarkId = createdBookmark->GetId();
  frm()->UpdatePlacePageInfoForCurrentSelection(buildInfo);

  return CreateMapObject(env, g_framework->GetPlacePageInfo());
}

JNIEXPORT jlong Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeGetLastEditedCategory(JNIEnv *, jobject)
{
  return static_cast<jlong>(frm()->LastEditedBMCategory());
}

JNIEXPORT jint Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeGetLastEditedColor(JNIEnv *, jobject)
{
  return static_cast<jint>(kml::GetEffectiveColor(frm()->LastEditedBMColor()).GetARGB());
}

JNIEXPORT void Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeLoadBookmarksFile(JNIEnv * env, jclass,
                                                                                               jstring path,
                                                                                               jboolean isTemporaryFile)
{
  frm()->AddBookmarksFile(jni::ToNativeString(env, path), isTemporaryFile);
}

JNIEXPORT jboolean JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeIsAsyncBookmarksLoadingInProgress(JNIEnv *, jclass)
{
  return static_cast<jboolean>(frm()->GetBookmarkManager().IsAsyncLoadingInProgress());
}

JNIEXPORT jboolean JNICALL Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeIsVisible(JNIEnv *, jobject,
                                                                                                   jlong catId)
{
  return static_cast<jboolean>(frm()->GetBookmarkManager().IsVisible(static_cast<kml::MarkGroupId>(catId)));
}

JNIEXPORT void JNICALL Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeSetVisibility(JNIEnv *, jobject,
                                                                                                   jlong catId,
                                                                                                   jboolean isVisible)
{
  frm()->GetBookmarkManager().GetEditSession().SetIsVisible(static_cast<kml::MarkGroupId>(catId), isVisible);
}
JNIEXPORT jobject Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeUpdateBookmarkPlacePage(JNIEnv * env,
                                                                                                        jobject,
                                                                                                        jlong bmkId)
{
  if (!frm()->HasPlacePageInfo())
    return nullptr;

  auto & info = g_framework->GetPlacePageInfo();
  auto buildInfo = info.GetBuildInfo();
  buildInfo.m_userMarkId = static_cast<kml::MarkId>(bmkId);
  frm()->UpdatePlacePageInfoForCurrentSelection(buildInfo);

  return CreateMapObject(env, g_framework->GetPlacePageInfo());
}

JNIEXPORT void Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeUpdateTrackPlacePage(JNIEnv * env, jobject)
{
  if (!frm()->HasPlacePageInfo())
    return;

  frm()->UpdatePlacePageInfoForCurrentSelection();
}

JNIEXPORT jobject Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeGetBookmarkInfo(JNIEnv * env, jobject,
                                                                                                jlong bmkId)
{
  auto const bookmark = frm()->GetBookmarkManager().GetBookmark(static_cast<kml::MarkId>(bmkId));
  if (!bookmark)
    return nullptr;

  auto title = jni::ToJavaString(env, bookmark->GetPreferredName());
  auto description = jni::ToJavaString(env, bookmark->GetDescription());
  auto featureType = jni::ToJavaString(env, kml::GetLocalizedFeatureType(bookmark->GetData().m_featureTypes));
  auto color = static_cast<jint>(bookmark->GetColorForRendering().GetARGB());
  auto iconType = static_cast<jint>(bookmark->GetData().m_icon);
  auto coords = jni::GetNewParcelablePointD(env, bookmark->GetPivot());
  auto scale = static_cast<jdouble>(bookmark->GetScale());
  auto address = jni::ToJavaString(env, frm()->GetAddressAtPoint(bookmark->GetPivot()).FormatAddress());

  return env->NewObject(g_bookmarkInfoClass, g_bookmarkInfoConstructor, static_cast<jlong>(bookmark->GetGroupId()),
                        static_cast<jlong>(bmkId), title, description, featureType, color, iconType, coords, scale,
                        address);
}

JNIEXPORT jobject Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeGetTrack(JNIEnv * env, jobject,
                                                                                         jlong trackId,
                                                                                         jclass trackClazz)
{
  // Track(long trackId, long categoryId, boolean isRelationTrack, String name, String lengthString, int color,
  //       boolean isVisible)
  static jmethodID const cId =
      jni::GetConstructorID(env, trackClazz, "(JJZLjava/lang/String;Lapp/organicmaps/sdk/util/Distance;IZ)V");
  auto const kmlTrackId = static_cast<kml::TrackId>(trackId);
  auto const * nTrack = frm()->GetBookmarkManager().GetTrack(kmlTrackId);

  ASSERT(nTrack, ("Track must not be null with id:)", trackId));

  auto const isRelationTrack = static_cast<jboolean>(kmlTrackId == kml::kTempRelationTrackId);
  auto const categoryId = isRelationTrack ? kml::kInvalidMarkGroupId : nTrack->GetGroupId();
  return env->NewObject(trackClazz, cId, trackId, static_cast<jlong>(categoryId), isRelationTrack,
                        jni::ToJavaString(env, nTrack->GetName()),
                        ToJavaDistance(env, platform::Distance::CreateFormatted(nTrack->GetLengthMeters())),
                        nTrack->GetColor(0).GetARGB(), static_cast<jboolean>(nTrack->IsVisible()));
}

JNIEXPORT jboolean JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeIsUsedCategoryName(JNIEnv * env, jclass, jstring name)
{
  return static_cast<jboolean>(frm()->GetBookmarkManager().IsUsedCategoryName(jni::ToNativeString(env, name)));
}

JNIEXPORT void Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativePrepareForSearch(JNIEnv *, jclass,
                                                                                              jlong catId)
{
  frm()->GetBookmarkManager().PrepareForSearch(static_cast<kml::MarkGroupId>(catId));
}

JNIEXPORT jboolean JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeAreAllCategoriesInvisible(JNIEnv *, jclass)
{
  return static_cast<jboolean>(frm()->GetBookmarkManager().AreAllCategoriesInvisible());
}

JNIEXPORT jboolean JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeAreAllCategoriesVisible(JNIEnv *, jclass)
{
  return static_cast<jboolean>(frm()->GetBookmarkManager().AreAllCategoriesVisible());
}

JNIEXPORT void Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeSetAllCategoriesVisibility(
    JNIEnv *, jclass, jboolean visible)
{
  frm()->GetBookmarkManager().SetAllCategoriesVisibility(static_cast<bool>(visible));
}

JNIEXPORT void Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeSetTrackVisibility(JNIEnv *, jclass,
                                                                                                jlong trackId,
                                                                                                jboolean visible)
{
  frm()->SetTrackVisibility(static_cast<kml::TrackId>(trackId), static_cast<bool>(visible));
}

JNIEXPORT void Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativePrepareTrackFileForSharing(JNIEnv * env,
                                                                                                        jclass,
                                                                                                        jlong trackId,
                                                                                                        jint fileType)
{
  frm()->GetBookmarkManager().PrepareTrackFileForSharing(static_cast<kml::TrackId>(trackId),
                                                         [env](BookmarkManager::SharingResult const & result)
  { OnPreparedFileForSharing(env, result); }, static_cast<FileType>(fileType));
}

JNIEXPORT void Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativePrepareFileForSharing(JNIEnv * env, jclass,
                                                                                                   jlongArray catIds,
                                                                                                   jint fileType)
{
  auto catIdsVector = jni::ToNativeLongVector<kml::GroupIdCollection>(env, catIds);
  frm()->GetBookmarkManager().PrepareFileForSharing(std::move(catIdsVector),
                                                    [env](BookmarkManager::SharingResult const & result)
  { OnPreparedFileForSharing(env, result); }, static_cast<FileType>(fileType));
}

JNIEXPORT void Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeSetNotificationsEnabled(JNIEnv *, jclass,
                                                                                                     jboolean enabled)
{
  frm()->GetBookmarkManager().SetNotificationsEnabled(static_cast<bool>(enabled));
}

JNIEXPORT jboolean JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeAreNotificationsEnabled(JNIEnv *, jclass)
{
  return static_cast<jboolean>(frm()->GetBookmarkManager().AreNotificationsEnabled());
}

JNIEXPORT jobject JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeGetBookmarkCategory(JNIEnv * env, jobject, jlong id)
{
  return ToJavaBookmarkCategory(env, static_cast<kml::MarkGroupId>(id));
}

JNIEXPORT jobjectArray JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeGetBookmarkCategories(JNIEnv * env, jobject)
{
  auto const & bm = frm()->GetBookmarkManager();
  auto const & ids = bm.GetSortedBmGroupIdList();

  return ToJavaBookmarkCategories(env, ids);
}

JNIEXPORT jint JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeGetBookmarkCategoriesCount(JNIEnv * env, jobject)
{
  auto const & bm = frm()->GetBookmarkManager();
  auto const count = bm.GetBmGroupsCount();

  return static_cast<jint>(count);
}

JNIEXPORT void Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeGetSortedCategory(
    JNIEnv * env, jobject, jlong catId, jint sortingType, jboolean hasMyPosition, jdouble lat, jdouble lon,
    jlong timestamp)
{
  auto & bm = frm()->GetBookmarkManager();
  BookmarkManager::SortParams sortParams;
  sortParams.m_groupId = static_cast<kml::MarkGroupId>(catId);
  sortParams.m_sortingType = static_cast<BookmarkManager::SortingType>(sortingType);
  sortParams.m_hasMyPosition = static_cast<bool>(hasMyPosition);
  sortParams.m_myPosition = mercator::FromLatLon(static_cast<double>(lat), static_cast<double>(lon));
  sortParams.m_onResults =
      std::bind(&OnCategorySortingResults, env, timestamp, std::placeholders::_1, std::placeholders::_2);

  bm.GetSortedCategory(sortParams);
}

JNIEXPORT void JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeSetElevationCurrentPositionChangedListener(JNIEnv * env,
                                                                                                         jclass)
{
  frm()->GetBookmarkManager().SetElevationMyPositionChangedCallback([env](kml::TrackId trackId, double distance)
  { OnElevationCurPositionChanged(env, trackId, distance); });
}

JNIEXPORT void JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeRemoveElevationCurrentPositionChangedListener(JNIEnv *,
                                                                                                            jclass)
{
  frm()->GetBookmarkManager().SetElevationMyPositionChangedCallback(nullptr);
}

JNIEXPORT void Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeSetElevationActivePoint(
    JNIEnv *, jclass, jlong trackId, jdouble distanceInMeters)
{
  auto & bm = frm()->GetBookmarkManager();
  auto const id = static_cast<kml::TrackId>(trackId);
  bm.SetElevationActivePoint(id, static_cast<double>(distanceInMeters));
  bm.OnTrackSelected(id);
}

JNIEXPORT void Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeClearElevationActivePoint(JNIEnv *,
                                                                                                        jclass)
{
  frm()->GetBookmarkManager().OnTrackDeselected();
  frm()->DeactivateMapSelectionCircle(false /* restoreViewport */);
}

JNIEXPORT void JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeSetElevationActiveChangedListener(JNIEnv * env, jclass)
{
  frm()->GetBookmarkManager().SetElevationActivePointChangedCallback([env](kml::TrackId trackId, double distance)
  { OnElevationActivePointChanged(env, trackId, distance); });
}

JNIEXPORT void JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeRemoveElevationActiveChangedListener(JNIEnv *, jclass)
{
  frm()->GetBookmarkManager().SetElevationActivePointChangedCallback(nullptr);
}

JNIEXPORT jboolean JNICALL
Java_app_organicmaps_sdk_widget_placepage_PlacePageButtonFactory_nativeHasRecentlyDeletedBookmark(JNIEnv *, jclass)
{
  return frm()->GetBookmarkManager().HasRecentlyDeletedBookmark();
}

/**
 * Add by RobinChien at 2020/07/07
 * Refactoring Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeAddBookmark
 * */
JNIEXPORT jlong JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeAddBookmark(
        JNIEnv * env, jobject thiz, jlong groupId, jstring name, jstring description, jint color, double lat, double lon,
        jint iconType, jstring waypointNumber, jint waypointDepth)
{

    BookmarkManager & bmMng = frm()->GetBookmarkManager();

    kml::BookmarkData bmData;
    kml::LocalizableString bmName;
    kml::SetDefaultStr(bmName, jni::ToNativeString(env, name));
    bmData.m_name = bmName;

    kml::LocalizableString bmDescription;
    kml::SetDefaultStr(bmDescription, jni::ToNativeString(env, description));
    bmData.m_description = bmDescription;

    if (iconType == 0) {
        bmData.m_icon = kml::BookmarkIcon::Start;
    } else if(iconType == 1) {
        bmData.m_icon = kml::BookmarkIcon::Finish;
    } else {
        bmData.m_icon = kml::BookmarkIcon::None;
    }

    bmData.m_color = kml::MakeCustomBookmarkColorData(dp::Color::FromARGB(static_cast<uint32_t>(color)));
    bmData.m_point = mercator::FromLatLon(lat, lon);
    if (waypointNumber != nullptr)
        bmData.m_properties[kHikingbookWaypointNumberProperty] = jni::ToNativeString(env, waypointNumber);
    bmData.m_properties[kHikingbookWaypointDepthProperty] = std::to_string(waypointDepth);
    auto *bookmark = bmMng.GetEditSession().CreateBookmark(std::move(bmData),
                                                           static_cast<kml::MarkGroupId>(groupId));
    if (bookmark == nullptr) {
        return LLONG_MAX;
    }

    bookmark->SetScale(std::max(scales::GetUpperComfortScale(), frm()->GetDrawScale()));
    return static_cast<jlong>(bookmark->GetId());
}

/**
 * Add by RobinChien at 2020/07/09
 * Add method to search cateory ID with name
 * */
JNIEXPORT void JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeUpdateBookmark(
        JNIEnv * env, jobject thiz, jlong bookmarkID, jstring name, jstring description, jint color, double lat, double lon)
{
    kml::BookmarkData bmData;
    kml::LocalizableString bmName;
    kml::SetDefaultStr(bmName, jni::ToNativeString(env, name));
    bmData.m_name = bmName;

    kml::LocalizableString bmDescription;
    kml::SetDefaultStr(bmDescription, jni::ToNativeString(env, description));
    bmData.m_description = bmDescription;

    bmData.m_color = kml::MakeCustomBookmarkColorData(dp::Color::FromARGB(static_cast<uint32_t>(color)));
    bmData.m_point = mercator::FromLatLon(lat, lon);

    frm()->GetBookmarkManager().GetEditSession().UpdateBookmark(static_cast<kml::MarkId>(bookmarkID),
                                                                std::move(bmData));
}

JNIEXPORT void JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeUpdateWaypointBookmark(
    JNIEnv * env, jobject, jlong bookmarkId, jstring description, jint color, jdouble lat, jdouble lon,
    jstring waypointNumber, jint waypointDepth)
{
  auto & framework = *frm();
  auto & manager = framework.GetBookmarkManager();
  auto const id = static_cast<kml::MarkId>(bookmarkId);
  auto const * bookmark = manager.GetBookmark(id);
  if (bookmark == nullptr)
    return;

  auto data = bookmark->GetData();
  kml::SetDefaultStr(data.m_description, jni::ToNativeString(env, description));
  data.m_color = kml::MakeCustomBookmarkColorData(dp::Color::FromARGB(static_cast<uint32_t>(color)));
  data.m_point = mercator::FromLatLon(lat, lon);
  data.m_properties[kHikingbookWaypointNumberProperty] = jni::ToNativeString(env, waypointNumber);
  data.m_properties[kHikingbookWaypointDepthProperty] = std::to_string(waypointDepth);
  {
    auto session = manager.GetEditSession();
    session.UpdateBookmark(id, data);
  }

  if (framework.HasPlacePageInfo() && framework.GetCurrentPlacePageInfo().GetBookmarkId() == id)
  {
    // Rebuild the selected marker at its updated position without changing the viewport or follow mode.
    place_page::BuildInfo info;
    info.m_userMarkId = id;
    info.m_mercator = data.m_point;
    info.m_animateSelection = false;
    framework.BuildAndSetPlacePageInfo(info);
  }
}

/**
 * Add by RobinChien at 2020/07/09
 * Add method to delete all bookmark in category
 * */
JNIEXPORT void JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeDeleteAllBookmarkWithCategory(
        JNIEnv * env, jobject thiz, jlong catId)
{
    auto const bookmarkIDs = frm()->GetBookmarkManager().GetUserMarkIds(
            static_cast<kml::MarkGroupId>(catId));
    for (auto const bookmarkID : bookmarkIDs) {
        frm()->GetBookmarkManager().GetEditSession().DeleteBookmark(static_cast<kml::MarkId>(bookmarkID));
    }
}

/**
 * Add by RobinChien at 2020/07/09
 * Add method to search bookmark ID with name
 * */
JNIEXPORT jlong JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeSearchBookmarkIDWithName(
        JNIEnv * env, jobject thiz, jstring bookmarkName, jlong catId)
{
    if (!bookmarkName)
        return LLONG_MAX;

    auto const bookmarkIDs = frm()->GetBookmarkManager().GetUserMarkIds(
            static_cast<kml::MarkGroupId>(catId));
    for (auto const bookmarkID : bookmarkIDs) {
        auto bookmark = frm()->GetBookmarkManager().GetBookmark(bookmarkID);
        if (!bookmark) {
            continue;
        }
        if (bookmark->GetPreferredName() == jni::ToNativeString(env, bookmarkName)) {
            return bookmarkID;
        }
    }
    return LLONG_MAX;
}

/**
 * Add by RobinChien at 2020/07/09
 * Add method to search category ID with name
 * */
JNIEXPORT jlong JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeSearchCategoryIDWithName(
        JNIEnv * env, jobject thiz, jstring name)
{
    if (!name)
        return LLONG_MAX;

    auto const categoryID = frm()->GetBookmarkManager().GetCategoryId(jni::ToNativeString(env, name));
    return (categoryID != kml::kInvalidMarkGroupId) ? categoryID : LLONG_MAX;
}

JNIEXPORT jlong JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeAddTracks(
        JNIEnv * env, jobject thiz, jlong catId, jstring name, jstring description, jobjectArray multipleLineLocations,
        jobjectArray timestamps, jint color, double width, jint borderColor)
{
    if (!frm()->GetBookmarkManager().HasBmCategory(catId)) {
        return kml::kInvalidTrackId;
    }

    kml::TrackData trackData;
    const jsize numLines = env->GetArrayLength(multipleLineLocations);
    for (jsize i = 0; i < numLines; ++i) {
        jobject jlocationsObject = env->GetObjectArrayElement(multipleLineLocations, i);
        auto jlocationsArray = reinterpret_cast<jobjectArray>(jlocationsObject);
        const jsize locationsSize = env->GetArrayLength(jlocationsArray);
        kml::MultiGeometry::LineT points;
        points.reserve(locationsSize);

        jobject jtimestampsArray = env->GetObjectArrayElement(timestamps, i);
        auto timestampsDoubleArray = reinterpret_cast<jdoubleArray>(jtimestampsArray);
        const jsize timestampsSize = env->GetArrayLength(timestampsDoubleArray);
        double *timestampData = nullptr;
        if (timestampsSize > 0) {
            timestampData = env->GetDoubleArrayElements(timestampsDoubleArray, nullptr);
            if (!timestampData)
                return kml::kInvalidTrackId;
        }
        kml::MultiGeometry::TimeT pointTimestamps;
        pointTimestamps.reserve(locationsSize);
        for (jsize j = 0; j < locationsSize; ++j) {
            jobject jlocationArray = env->GetObjectArrayElement(jlocationsArray, j);
            auto locationDoubleArray = reinterpret_cast<jdoubleArray>(jlocationArray);
            const jsize sizeLocationDoubleArray = env->GetArrayLength(locationDoubleArray);
            if (sizeLocationDoubleArray >= 2) {
                jdouble locationData[3] = {};
                env->GetDoubleArrayRegion(locationDoubleArray, 0, std::min<jsize>(3, sizeLocationDoubleArray),
                                          locationData);
                if (env->ExceptionCheck()) {
                    if (timestampData)
                        env->ReleaseDoubleArrayElements(timestampsDoubleArray, timestampData, JNI_ABORT);
                    return kml::kInvalidTrackId;
                }
                double lat = locationData[0];
                double lon = locationData[1];
                double altitude = 0;
                if (sizeLocationDoubleArray >= 3) {
                    altitude = locationData[2];
                }
                m2::PointD const point(mercator::FromLatLon(lat, lon));
                if (points.empty() || points.back().GetPoint() != point) {
                    points.emplace_back(point, altitude);
                    if (j < timestampsSize) {
                        // Android Location.getTime() is in milliseconds. KML stores seconds.
                        auto const timestamp = timestampData[j] / 1000.0;
                        pointTimestamps.emplace_back(timestamp);

                        auto const trackDataTimestamp = std::chrono::system_clock::from_time_t(time_t(timestamp));
                        if (trackDataTimestamp < trackData.m_timestamp) {
                            trackData.m_timestamp = trackDataTimestamp;
                        }
                    }

                }
            }
            env->DeleteLocalRef(jlocationArray);
        }
        if (timestampData)
            env->ReleaseDoubleArrayElements(timestampsDoubleArray, timestampData, JNI_ABORT);
        env->DeleteLocalRef(jtimestampsArray);
        if (points.size() >= 2) {
            if (!kml::MultiGeometry::IsValidSectionTimestamps(pointTimestamps, points.size()))
                pointTimestamps.clear();
            trackData.m_geometry.m_lines.emplace_back(std::move(points));
            trackData.m_geometry.m_timestamps.emplace_back(std::move(pointTimestamps));
        }
        env->DeleteLocalRef(jlocationsObject);
    }

    if (trackData.m_geometry.m_lines.empty()) {
        return kml::kInvalidTrackId;
    }

    kml::LocalizableString trackName;
    kml::SetDefaultStr(trackName, jni::ToNativeString(env, name));
    trackData.m_name = trackName;

    kml::LocalizableString trackDescription;
    kml::SetDefaultStr(trackDescription, jni::ToNativeString(env, description));
    trackData.m_description = trackDescription;

    kml::ColorData colorData;
    colorData.m_rgba = dp::Color::FromARGB(static_cast<uint32_t>(color)).GetRGBA();

    auto const resolvedBorderColor = dp::Color::FromARGB(static_cast<uint32_t>(borderColor));
    if (resolvedBorderColor.GetAlpha() > 0) {
        kml::TrackLayer borderLayer;
        borderLayer.m_color = kml::MakeCustomBookmarkColorData(resolvedBorderColor);
        borderLayer.m_lineWidth = width + kTrackLineBorderWidth;
        trackData.m_layers.emplace_back(borderLayer);
    }

    kml::TrackLayer trackLayer;
    trackLayer.m_color = colorData;
    trackLayer.m_lineWidth = width;
    trackData.m_layers.emplace_back(trackLayer);

    auto editSession = frm()->GetBookmarkManager().GetEditSession();
    auto track = editSession.CreateTrack(std::move(trackData));
    if (track == nullptr) {
        return kml::kInvalidTrackId;
    }
    track->SetShowsSelectionArrows(false);
    long trackId = track->GetId();
    editSession.AttachTrack(trackId, catId);

    return trackId;
}

JNIEXPORT void JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeDeleteAllTracksInCategory(
        JNIEnv * env, jobject thiz, jlong catId)
{
    auto const trackIds = frm()->GetBookmarkManager().GetTrackIds(static_cast<kml::MarkGroupId>(catId));
    for (auto const trackId : trackIds) {
        frm()->GetBookmarkManager().GetEditSession().DeleteTrack(trackId);
    }
}

/**
 * Add by RobinChien 2020/07/10
 * */
int lineID = 0;
JNIEXPORT jint JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeDrawLineWithLocations(
        JNIEnv * env, jobject thiz, jobjectArray locations, jint color, double width, double borderWidth,
        jstring identifier)
{
    const jsize size = env->GetArrayLength(locations);
    std::vector<m2::PointD> points;
    points.reserve(size);
    for (jsize i = 0; i < size; ++i) {
        jobject jlocationArray = env->GetObjectArrayElement(locations, i);
        auto locationDoubleArray = reinterpret_cast<jdoubleArray>(jlocationArray);
        const jsize sizeLocationDoubleArray = env->GetArrayLength(locationDoubleArray);
        if (sizeLocationDoubleArray >= 2) {
            jdouble locationData[2];
            env->GetDoubleArrayRegion(locationDoubleArray, 0, 2, locationData);
            double lat = locationData[0];
            double lon = locationData[1];
            m2::PointD const point(mercator::FromLatLon(lat, lon));
            if (points.empty() || points.back() != point) {
                points.emplace_back(point);
            }
        }
        env->DeleteLocalRef(jlocationArray);
    }
    if (points.size() < 2) {
        return 0;
    }

    auto const visualScale = df::VisualParams::Instance().GetVisualScale();
    auto const visualWidth = width * visualScale;

    jint result = 0;
    std::string lineIdentifier;
    if (identifier != nullptr) {
        lineIdentifier = jni::ToNativeString(env, identifier);
    } else {
        lineID++;
        result = lineID;
        lineIdentifier = std::to_string(lineID);
    }

    auto & drapeApi = frm()->GetDrapeApi();
    auto const outlineIdentifier = lineIdentifier + "-outline";
    if (borderWidth > 0) {
        // Draw the outline separately so its round joins stay behind the foreground line.
        drapeApi.AddLine(outlineIdentifier, df::DrapeApiLineData(points, dp::Color::White())
                                             .Width(visualWidth + borderWidth * visualScale)
                                             .BelowUserMarks());
    } else if (identifier != nullptr) {
        drapeApi.RemoveLine(outlineIdentifier);
    }
    drapeApi.AddLine(lineIdentifier, df::DrapeApiLineData(points, dp::Color::FromARGB(static_cast<uint32_t>(color)))
                                         .Width(visualWidth)
                                         .BelowUserMarks());
    return result;
}

JNIEXPORT void JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeRemoveLine(
        JNIEnv * env, jobject thiz, jint lineID)
{
    frm()->GetDrapeApi().RemoveLine(std::to_string(lineID) + "-outline");
    frm()->GetDrapeApi().RemoveLine(std::to_string(lineID));
}

JNIEXPORT void JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeClearLines(
        JNIEnv * env, jobject thiz)
{
    frm()->GetDrapeApi().Clear();
}

JNIEXPORT jint JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeDrawCircle(JNIEnv * env, jobject thiz, jdouble lat, jdouble lon, jdouble radius, jint color, jdouble width)
{
    std::vector<m2::PointD> points = ms::CreateCircleGeometryOnEarth(ms::LatLon(static_cast<double>(lat), static_cast<double>(lon)), radius, 1);

    lineID++;
    frm()->GetDrapeApi().AddLine(
        std::to_string(lineID),
        df::DrapeApiLineData(points, dp::Color::FromARGB(static_cast<uint32_t>(color)))
            .Width(static_cast<double>(width)));
    return lineID;
}

JNIEXPORT void JNICALL
Java_app_organicmaps_sdk_bookmarks_data_BookmarkManager_nativeResetRecentlyDeletedBookmark(JNIEnv *)
{
    frm()->GetBookmarkManager().ResetRecentlyDeletedBookmark();
}

}  // extern "C"
