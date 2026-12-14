import AppKit
import SwiftUI

struct SerialConsoleText: NSViewRepresentable {
    let text: String
    let findRequest: Int

    final class Coordinator {
        var handledFindRequest = 0
    }

    func makeCoordinator() -> Coordinator { Coordinator() }

    func makeNSView(context: Context) -> NSScrollView {
        let scroll = NSTextView.scrollableTextView()
        scroll.hasVerticalScroller = true
        if let editor = scroll.documentView as? NSTextView {
            editor.font = .monospacedSystemFont(ofSize: 11, weight: .regular)
            editor.textColor = .white
            editor.backgroundColor = NSColor(white: 0.08, alpha: 1)
            scroll.drawsBackground = true
            scroll.backgroundColor = editor.backgroundColor
            editor.isEditable = false
            editor.isSelectable = true
            editor.usesFindBar = true
            editor.isIncrementalSearchingEnabled = true
            editor.textContainerInset = NSSize(width: 6, height: 6)
        }
        return scroll
    }

    func updateNSView(_ scroll: NSScrollView, context: Context) {
        guard let editor = scroll.documentView as? NSTextView else { return }
        if editor.string != text {
            let atBottom = editor.string.isEmpty || scroll.documentVisibleRect.maxY >= editor.bounds.maxY - 20
            let old = editor.string
            if text.utf8.starts(with: old.utf8) {
                let storage = editor.textStorage
                let end = storage?.length ?? 0
                let appended = NSAttributedString(string: (text as NSString).substring(from: end),
                                                  attributes: [.foregroundColor: NSColor.white,
                                                               .font: NSFont.monospacedSystemFont(ofSize: 11, weight: .regular)])
                storage?.replaceCharacters(in: NSRange(location: end, length: 0), with: appended)
            } else {
                editor.string = text
                editor.textColor = .white
            }
            if atBottom && !scroll.isFindBarVisible {
                editor.scrollRangeToVisible(NSRange(location: (text as NSString).length, length: 0))
            }
        }
        if findRequest != context.coordinator.handledFindRequest {
            context.coordinator.handledFindRequest = findRequest
            editor.window?.makeFirstResponder(editor)
            let item = NSMenuItem()
            item.tag = NSTextFinder.Action.showFindInterface.rawValue
            editor.performFindPanelAction(item)
        }
    }
}
