/*
 * NearbyPlace.java
 * Hikingbook
 *
 * Created by Codex on 2026/12/3.
 * Copyright © 2026 Zheng-Xiang Ke. All rights reserved.
 */
package app.organicmaps.sdk.search;

import androidx.annotation.Keep;
import androidx.annotation.NonNull;

/** A named offline place and its distance from the lookup location. */
@Keep
public final class NearbyPlace
{
  @NonNull
  public final String name;
  public final double distanceMeters;

  public NearbyPlace(@NonNull String name, double distanceMeters)
  {
    this.name = name;
    this.distanceMeters = distanceMeters;
  }
}
