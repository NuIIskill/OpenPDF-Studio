#include "ui/protect/PermissionGate.hpp"

#include "app/AppSettings.hpp"
#include "ui/DocumentView.hpp"
#include "ui/panels/LeftSidebar.hpp"
#include "ui/view/DocumentInfoLoader.hpp"

#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>

namespace {

QString refusal(PermissionGate::Action action)
{
    using A = PermissionGate::Action;
    switch (action) {
    case A::Print:
    case A::PrintHighQuality:
        return PermissionGate::tr("This document does not allow printing.");
    case A::Copy:      return PermissionGate::tr("This document does not allow copying text.");
    case A::Modify:
    case A::RemoveSignature:
        return PermissionGate::tr("This document does not allow changing its content.");
    case A::Annotate:  return PermissionGate::tr("This document does not allow adding comments.");
    case A::FillForms: return PermissionGate::tr("This document does not allow filling in forms.");
    case A::Assemble:
        return PermissionGate::tr("This document does not allow inserting, deleting and rotating pages.");
    case A::ChangeProtection:
        return PermissionGate::tr("The restrictions of this document can only be changed by its owner.");
    }
    return {};
}

// A signature that locks the document stays in force whatever the permissions say; only
// taking it off lifts the lock.
bool locked(const DocumentView *view, PermissionGate::Action action)
{
    using A = PermissionGate::Action;
    return view && view->documentInfo()->info().lockedBySignature() && action != A::Print
        && action != A::PrintHighQuality && action != A::Copy && action != A::RemoveSignature;
}

}

bool PermissionGate::allowed(const DocumentView *view, Action action)
{
    if (locked(view, action)) return false;
    if (!view || !AppSettings().respectPermissions()) return true;
    const DocumentInfo::Permissions p = view->permissions();
    switch (action) {
    case Action::Print:     return p.print;
    case Action::PrintHighQuality: return p.printHighRes;
    case Action::Copy:      return p.copy;
    case Action::Modify:
    case Action::RemoveSignature: return p.modify;
    case Action::Annotate:  return p.annotate;
    case Action::FillForms: return p.fillForms;
    case Action::Assemble:  return p.assemble;
    case Action::ChangeProtection:
        return p.print && p.printHighRes && p.modify && p.copy && p.annotate && p.fillForms
            && p.assemble && p.accessibility;
    }
    return true;
}

bool PermissionGate::request(DocumentView *view, Action action, QWidget *parent)
{
    if (allowed(view, action)) return true;
    if (locked(view, action)) return notLocked(view, parent);
    QString message = refusal(action) + QLatin1Char('\n')
                    + tr("Enter the permissions password to lift its restrictions:");
    for (;;) {
        bool ok = false;
        const QString password = QInputDialog::getText(parent, tr("Restricted document"), message,
                                                       QLineEdit::Password, {}, &ok);
        if (!ok) return false;
        if (view->unlockPermissions(password)) return true;
        message = tr("Wrong permissions password. Please try again:");
    }
}

bool PermissionGate::notLocked(const DocumentView *view, QWidget *parent)
{
    if (!locked(view, Action::Modify)) return true;
    QMessageBox::information(parent, tr("Locked document"),
                             tr("This document was locked when it was signed and can no longer be "
                                "changed.\n\nTo change it, remove the signature in the document "
                                "information."));
    return false;
}

std::optional<PermissionGate::Action> PermissionGate::forTool(const QString &toolId)
{
    for (const ToolDef &tool : LeftSidebar::toolCatalog()) {
        if (tool.id != toolId) continue;
        if (!tool.needsEditMode) return std::nullopt;
        if (toolId == QLatin1String("text") || toolId == QLatin1String("image")
                || toolId == QLatin1String("redact"))
            return Action::Modify;
        return Action::Annotate;
    }
    return std::nullopt;
}
