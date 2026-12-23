// PreviewPane: which of its tools show for what is in it, and "Show as…".
#include "ui/preview_pane.h"

#include <QMenu>
#include <QSignalBlocker>

#include "core/preview_lines.h"
#include "core/syntax.h"
#include "core/text_check.h"
#include "ui/mdi.h"
#include "ui/moving_picture.h"

namespace fileem::ui {

void PreviewPane::set_tools_enabled(bool on) {
    for (QToolButton* b : tools_) {
        b->setEnabled(on);
    }
    update_image_tools();
}

void PreviewPane::update_image_tools() {
    const bool picture = content_ == Content::Image;
    const bool model = content_ == Content::Model3d;
    model_tools_->setVisible(model);  // the 3D controls; turning is there, not on the picture's rotate buttons
    // turning and saving the turned picture are for pictures only (asked for 2026-12-08: not on text and the rest)
    button(QStringLiteral("preview-rotate-left"))->setVisible(picture);
    button(QStringLiteral("preview-rotate-right"))->setVisible(picture);
    save_->setVisible(picture);
    update_moving_button();
    // 100% means nothing for a 3D view
    button(QStringLiteral("preview-actual"))->setEnabled(!model && content_ != Content::Message && content_ != Content::Audio);
    wrap_->setVisible(content_ == Content::Text);  // rendered Markdown always wraps
    const bool text = content_ == Content::Text;
    show_line_filter_bar(line_filter_wanted_ && text);
    line_filter_button_->setVisible(text);
    {
        const QSignalBlocker quiet(line_filter_button_);
        line_filter_button_->setChecked(line_filter_open());
    }
    colours_button_->setVisible(text && (log_file_ || language_ != nullptr));
    log_level_box_->setVisible(text && log_file_);
    format_button_->setVisible(text && check_kind_.has_value());
    format_button_->setEnabled(!view_filtered_ && !saving_text_);
    format_button_->setToolTip(view_filtered_ ? QStringLiteral("Show every line to format")
                                              : QStringLiteral("Format"));
    check_bar_->setVisible(text && check_kind_.has_value());
    log_level_count_->setVisible(text && log_file_ && !log_level_count_->text().isEmpty());
    {
        const QSignalBlocker quiet(colours_button_);
        colours_button_->setChecked(colours_);
    }
    const QString what = log_file_ ? QStringLiteral("Log colours")
                         : language_ != nullptr
                             ? QStringLiteral("%1 colours").arg(QString::fromUtf8(syntax::name(*language_)))
                             : QStringLiteral("Colours");
    colours_button_->setToolTip(what + (colours_ ? QStringLiteral(": on") : QStringLiteral(": off")));
    const bool readable = text || picture || content_ == Content::Markdown || content_ == Content::Message;
    view_as_button_->setVisible(view_as_offered_ && readable);
    view_as_button_->setEnabled(!editing_);
    view_as_button_->setToolTip(view_as_ == preview::ViewAs::Auto
                                    ? QStringLiteral("Show as…")
                                    : QStringLiteral("Shown as: %1").arg(QString::fromLatin1(preview::view_name(view_as_))));
    message_offer_->setVisible(view_as_offered_ && content_ == Content::Message);
    edit_button_->setVisible(text && !editing_);
    edit_button_->setEnabled(editable_ && !view_cut_);
    edit_button_->setToolTip(editable_ && view_cut_ ? QStringLiteral("A line of this text is too long to edit here")
                             : !editable_ ? (edit_why_not_.isEmpty() ? QStringLiteral("This file can't be edited here")
                                                                    : edit_why_not_)
                                        : QStringLiteral("Edit"));
    text_save_->setVisible(text && editing_);
    text_save_->setEnabled(!saving_text_ && has_unsaved_edits());
    edit_cancel_->setVisible(text && editing_);
    edit_cancel_->setEnabled(editing_ && !saving_text_);
    markdown_button_->setEnabled(!editing_);
    markdown_button_->setVisible(markdown_);
    {
        const QSignalBlocker quiet(markdown_button_);
        markdown_button_->setChecked(markdown_ && content_ == Content::Markdown);
    }
    const QString markdown_tip = content_ == Content::Markdown ? QStringLiteral("Show as text") : rendered_tip_;
    markdown_button_->setToolTip(markdown_tip);
    markdown_button_->setText(markdown_tip);
    markdown_button_->setAccessibleName(markdown_tip);
    find_button_->setVisible(content_ == Content::Text);
    show_find_bar(find_wanted_ && content_ == Content::Text);
    for (QToolButton* b : image_tools_) {
        b->setEnabled((picture && !saving_) || model);
        b->setToolTip(model ? (b == button(QStringLiteral("preview-rotate-left")) ? QStringLiteral("Turn left")
                                                                                  : QStringLiteral("Turn right"))
                            : b->text());
    }
    save_->setEnabled(picture && rotation_ != 0 && save_possible_ && !saving_);
    save_->setToolTip(model ? QStringLiteral("A view of a 3D model can't be saved")
                      : picture && !save_possible_ && !save_why_not_.isEmpty() ? save_why_not_
                                                                               : QStringLiteral("Save the turned picture"));
}

void PreviewPane::set_view_as(preview::ViewAs current, bool offered, bool java) {
    view_as_ = current;
    view_as_offered_ = offered;
    view_as_java_ = java;
    update_image_tools();
}

QMenu* PreviewPane::view_as_menu() {
    using preview::ViewAs;
    QMenu* menu = view_as_button_->menu();
    menu->clear();
    const auto add = [&](ViewAs view) {
        QAction* a = menu->addAction(QString::fromLatin1(preview::view_name(view)));
        a->setCheckable(true);
        a->setChecked(view == view_as_);
        connect(a, &QAction::triggered, this, [this, view] { emit view_as_chosen(view); });
    };
    menu->addSection(QStringLiteral("Show as"));
    add(ViewAs::Auto);
    menu->addSeparator();
    add(ViewAs::Text);
    add(ViewAs::Raw);
    menu->addSeparator();
    if (view_as_java_) {
        add(ViewAs::Java);
    }
    for (const ViewAs view : {ViewAs::Certificate, ViewAs::Json, ViewAs::Log, ViewAs::Markdown, ViewAs::Properties,
                              ViewAs::Xml, ViewAs::Yaml}) {
        add(view);
    }
    return menu;
}

void PreviewPane::update_moving_button() {
    moving_button_->setVisible(content_ == Content::Image && moving_->active());
    const QString tip = moving_->paused() ? QStringLiteral("Play") : QStringLiteral("Pause");
    moving_button_->setIcon(moving_->paused() ? mdi::icon("mdi2p-play") : mdi::icon("mdi2p-pause"));
    moving_button_->setToolTip(tip);
    moving_button_->setText(tip);
    moving_button_->setAccessibleName(tip);
}

}  // namespace fileem::ui
