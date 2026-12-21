#pragma once

#include "CoreMinimal.h"

class SWidget;
class UWorldBrowserFeature;

// The browser page and the riding captions. Both only paint what UWorldBrowserFeature holds, so
// headless clients and probes run the same logic without them.
namespace WorldBrowserWidgets
{
TSharedRef<SWidget> MakeBrowser(UWorldBrowserFeature* Feature);
TSharedRef<SWidget> MakeHud(UWorldBrowserFeature* Feature);
} // namespace WorldBrowserWidgets
