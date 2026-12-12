import AppKit
import SwiftUI

struct KeyboardDiagnosticsSheet: View {
    @ObservedObject var model: DeviceModel
    @Environment(\.dismiss) private var dismiss
    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            KeyDiagnosticsPanel(model: model)
            HStack {
                Spacer()
                Button("完成") { dismiss() }.keyboardShortcut(.cancelAction)
            }
        }.padding(20).frame(width: 640)
    }
}

struct AudioDiagnosticsSheet: View {
    @ObservedObject var model: DeviceModel
    @State private var otherWriters: Int?
    @Environment(\.dismiss) private var dismiss
    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            HelpSectionHeader("音频诊断", helpTitle: "音频诊断帮助") {
                HelpParagraph("首帧", "从 Mac 确认本次传音到音频桥首次输出有效样本计时。首帧序号表示最先收到的有效帧，可能受乱序影响。")
                HelpParagraph("输出空档", "首次输出后缺少有效样本的最长时段，包含缓冲耗尽后重新等待的时间。正常说话停顿仍有音频帧。")
                HelpParagraph("收帧与回调", "收帧间隔反映 Mac 接纳有效音频帧的节奏，回调间隔反映系统请求输出的节奏。两个最大值可能发生在不同时刻。")
                HelpParagraph("跳过旧帧", "每帧约 10 ms。大量音频积压时优先恢复实时输出，被跳过的声音无法补播。")
                HelpParagraph("结束时缓存", "停止时尚未播完的帧数，可能包含安静的片段。静音和停止会立即丢弃这些帧。")
                HelpParagraph("查看诊断", "只查看运行统计，不会开始传音或录音。")
            }.font(.title2.bold())
            LabeledContent("设备", value: model.connected ? model.name : "未连接")
            if model.connected { LabeledContent("连接方式", value: model.transportLabel) }
            if let output = model.blackHole {
                LabeledContent("输出状态", value: model.audioState.rawValue)
                if let db = output.decibels, db.isFinite {
                    LabeledContent("BlackHole 音量", value: String(format: "%.1f dB", db))
                }
                if let warning = output.warning { Text(warning).font(.callout).foregroundStyle(.orange) }
                if model.audioPrepared, let otherWriters, otherWriters > 0 {
                    Label("另有 \(otherWriters) 个进程使用 BlackHole 输出，可能混入其他声音。请检查这些应用的播放设备。",
                          systemImage: "speaker.wave.2")
                        .font(.callout).foregroundStyle(.orange).fixedSize(horizontal: false, vertical: true)
                }
            }
            Text(model.audioDiagnostics).font(.system(.callout, design: .monospaced))
                .textSelection(.enabled).fixedSize(horizontal: false, vertical: true)
                .frame(maxWidth: .infinity, alignment: .leading).padding(14)
                .background(.white.opacity(0.05), in: RoundedRectangle(cornerRadius: 8))
            HStack {
                Button("复制统计") {
                    NSPasteboard.general.clearContents()
                    NSPasteboard.general.setString(model.audioDiagnostics, forType: .string)
                }
                Spacer()
                Button("完成") { dismiss() }.keyboardShortcut(.cancelAction)
            }
        }.padding(24).frame(width: 520)
        .task(id: model.audioPrepared) {
            otherWriters = nil
            guard model.audioPrepared, #available(macOS 14.2, *) else { return }
            while !Task.isCancelled {
                let count = await model.otherAudioWriterCount()
                guard !Task.isCancelled else { return }
                otherWriters = count
                try? await Task.sleep(nanoseconds: 3_000_000_000)
            }
        }
    }
}

struct ChangeWiFiSheet: View {
    @ObservedObject var model: DeviceModel
    @Environment(\.dismiss) private var dismiss
    @State private var ssid = ""
    @State private var password = ""
    @State private var submitting = false
    @State private var error: String?
    @FocusState private var ssidFocused: Bool
    var body: some View {
        VStack(alignment: .leading, spacing: 18) {
            HelpSectionHeader("配置 Wi-Fi", helpTitle: "配置网络帮助") {
                HelpParagraph("验证与保存", "蓝牙或 Wi-Fi 连接均可提交配置。验证期间暂时断开，成功后保存并使用新 Wi-Fi；失败恢复原连接和原网络。设备配对与校准保留。请让 Mac 接入目标网络。")
                HelpParagraph("开放网络", "网络无需密码时，将密码留空。")
            }.font(.title2.bold())
            VStack(alignment: .leading, spacing: 6) {
                Text("网络名称")
                TextField("Wi-Fi 名称", text: $ssid).focused($ssidFocused)
                    .textFieldStyle(.roundedBorder)
            }
            .disabled(submitting)
            VStack(alignment: .leading, spacing: 6) {
                Text("密码")
                SecureField("开放网络留空", text: $password).textFieldStyle(.roundedBorder)
                    .onSubmit { submit() }
            }
            .disabled(submitting)
            if let error { Text(error).font(.callout).foregroundStyle(.red) }
            HStack {
                if submitting { ProgressView("正在提交…").controlSize(.small) }
                Spacer()
                Button("取消") { dismiss() }.keyboardShortcut(.cancelAction).disabled(submitting)
                Button("验证并使用 Wi-Fi") { submit() }.keyboardShortcut(.defaultAction)
                    .disabled(submitting || ssid.isEmpty || !model.canConfigureWiFi)
            }
        }.padding(24).frame(width: 420)
            .onAppear { ssidFocused = true }
            .onChange(of: ssid) { _ in error = nil }
            .onChange(of: password) { _ in error = nil }
    }
    private func submit() {
        guard !submitting, !ssid.isEmpty, model.canConfigureWiFi else { return }
        submitting = true; error = nil
        model.wifiSSID = ssid; model.wifiPassword = password
        Task {
            let accepted = await model.changeWifi()
            submitting = false
            if accepted { dismiss() } else { error = model.note }
        }
    }
}
