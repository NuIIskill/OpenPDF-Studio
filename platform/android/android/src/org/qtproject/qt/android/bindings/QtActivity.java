// Copyright (C) 2023 The Qt Company Ltd.
// Copyright (c) 2016, BogDan Vatra <bogdan@kde.org>
// SPDX-License-Identifier: LicenseRef-Qt-Commercial OR BSD-3-Clause

package org.qtproject.qt.android.bindings;

import android.content.Intent;
import android.os.Bundle;

import org.qtproject.qt.android.QtActivityBase;

/** Qt's template, but a document is not lost when Android had ended the app in the meantime. */
public class QtActivity extends QtActivityBase
{
    @Override
    public void onCreate(Bundle savedInstanceState)
    {
        com.openpdfstudio.android.LastExit.watch(this);
        // Back after Android ended it, the app restores its documents itself. The one it was
        // started with back then may be closed by now, or no longer open to it.
        if (savedInstanceState != null
                || (getIntent().getFlags() & Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY) != 0)
            setIntent(new Intent(Intent.ACTION_MAIN));
        setIntent(com.openpdfstudio.android.Documents.shared(getIntent()));
        super.onCreate(savedInstanceState);
    }

    @Override
    protected void onNewIntent(Intent sent)
    {
        Intent intent = com.openpdfstudio.android.Documents.shared(sent);
        // Qt looks at the intent of the activity once it has started, until then nobody listens.
        setIntent(intent);
        super.onNewIntent(intent);
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data)
    {
        com.openpdfstudio.android.Documents.note(data);
        super.onActivityResult(request, result, data);
    }
}
