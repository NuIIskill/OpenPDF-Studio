#pragma once

class DocumentView;

namespace PageFit {

/// The zoom at which the page is as wide as the view, but at most 100 % as on the desktop.
int zoom(const DocumentView *view);

}
