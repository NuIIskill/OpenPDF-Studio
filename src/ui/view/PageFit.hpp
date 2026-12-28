#pragma once

class DocumentView;

/// The zoom at which the page is as wide as the view, but at most 100 %.
namespace PageFit {

int zoom(const DocumentView *view);

}
