import SwiftUI

private let sportWhite = Color(red: 0.90, green: 0.93, blue: 0.96)
private let sportAmber = Color(red: 1.0, green: 0.80, blue: 0.33)
private let sportRed = Color(red: 0.95, green: 0.30, blue: 0.34)

/// Presentation only: every real reading comes from the shared OBD session.
/// The photo and native 3D preview are independent of the gauge.
struct SportDashboardView: View {
    @ObservedObject var connection: OBDConnection
    @Binding var styleID: String
    let connect: () -> Void
    let goHome: () -> Void
    @StateObject private var appearance = SportAppearance()
    @State private var showAppearance = false
    @State private var editingCar = false
    @AppStorage("sport.3d.turntablePitchDegrees") private var turntablePitchDegrees = 10.0
    @AppStorage("sport.3d.headlights") private var headlights = true
    @AppStorage("sport.3d.brakePreview") private var brakePreview = false
    @GestureState private var pinchScale: CGFloat = 1
    @GestureState private var twist: Angle = .zero
    @GestureState private var dragTranslation = CGSize.zero

    var body: some View {
        GeometryReader { geometry in
            let size = geometry.size
            TimelineView(.periodic(from: .now, by: 0.2)) { _ in
                let rpm = connection.shouldDisplay(.rpm) ? connection.value(for: .rpm) : nil
                let speed = connection.shouldDisplay(.speed) ? connection.value(for: .speed) : nil
                ZStack(alignment: .topLeading) {
                    backdrop
                    header
                        .frame(width: size.width - 16, height: 48)
                        .position(x: size.width / 2, y: 26)
                        .zIndex(2)
                    SportRPMRibbon(rpm: rpm)
                        .frame(width: size.width * 0.94, height: size.height * 0.40)
                        .position(x: size.width * 0.50, y: size.height * 0.34)
                        .zIndex(1)
                        .allowsHitTesting(false)
                    readings(rpm: rpm, speed: speed, size: size)
                        .frame(width: size.width * 0.40, alignment: .leading)
                        .position(x: size.width * 0.23, y: size.height * 0.75)
                        .zIndex(1)
                        .allowsHitTesting(false)
                    if !appearance.background.containsCar {
                    Group {
                        if appearance.car == .model3D {
                            SportCarScene(speed: speed, sampleTime: connection.readings[.speed]?.uptime, brightness: appearance.presentation.light,
                                        headlights: headlights, brakePreview: brakePreview, interactive: !editingCar, pitch: turntablePitchDegrees * .pi / 180)
                        } else {
                            Image(uiImage: appearance.carImage)
                                .resizable().scaledToFit()
                                .colorMultiply(Color(white: appearance.presentation.light))
                        }
                    }
                        .shadow(color: .black.opacity(0.65), radius: 12, y: 12)
                        .frame(width: size.width * 0.55, height: size.height * 0.58)
                        .scaleEffect(min(max(appearance.presentation.scale * Double(pinchScale), 0.6), 1.5))
                        .rotationEffect(appearance.car == .model3D ? .zero : .degrees(appearance.presentation.rotation) + twist)
                        .contentShape(Rectangle())
                        .gesture(carGesture(in: size), including: editingCar ? .all : .subviews)
                        .position(x: size.width * min(max(appearance.presentation.positionX + Double(dragTranslation.width / max(size.width, 1)), 0.05), 0.95),
                                  y: size.height * min(max(appearance.presentation.positionY + Double(dragTranslation.height / max(size.height, 1)), 0.05), 0.95))
                        .accessibilityLabel(appearance.car.title)
                        .accessibilityIdentifier("sport-car")
                    }
                    if appearance.car == .model3D && !appearance.background.containsCar && !editingCar {
                        Text("展台自动旋转 · 左右滑动加速 / 反转")
                            .font(.system(size: 9)).foregroundStyle(sportWhite.opacity(0.65))
                            .position(x: size.width * 0.72, y: size.height * 0.965)
                            .allowsHitTesting(false)
                    }
                    HStack {
                        Text("RPM × 1000")
                        Spacer()
                        if rpm == nil { Text(connection.stateDescription(for: .rpm)) }
                    }
                    .font(.system(size: 10, weight: .medium)).tracking(1)
                    .foregroundStyle(sportWhite.opacity(0.62))
                    .frame(width: size.width * 0.94)
                    .position(x: size.width * 0.50, y: size.height * 0.96)
                }
                .frame(width: size.width, height: size.height)
                .coordinateSpace(name: "sport-canvas")
                .overlay(alignment: .bottomLeading) {
                    if editingCar && !appearance.background.containsCar {
                        editControls.frame(width: min(320, size.width * 0.43))
                            .padding(.leading, 12).padding(.bottom, 8)
                    }
                }
            }
        }
        .background(Color.black.ignoresSafeArea())
        .statusBarHidden()
        .persistentSystemOverlays(.hidden)
        .sheet(isPresented: $showAppearance) { SportAppearanceSheet(appearance: appearance) }
        .onChange(of: appearance.background) { _, background in
            if background.containsCar { editingCar = false }
        }
    }

    private var backdrop: some View {
        GeometryReader { geometry in
            Image(uiImage: appearance.backgroundImage)
                .resizable().scaledToFill()
                .frame(width: geometry.size.width, height: geometry.size.height)
                .clipped()
                .overlay {
                    LinearGradient(stops: [
                        .init(color: .black.opacity(0.88), location: 0),
                        .init(color: .black.opacity(0.73), location: 0.36),
                        .init(color: .black.opacity(0.43), location: 0.70),
                        .init(color: .black.opacity(0.47), location: 1)
                    ], startPoint: .leading, endPoint: .trailing)
                }
                .overlay {
                    LinearGradient(colors: [.black.opacity(0.26), .clear, .black.opacity(0.45)],
                                   startPoint: .top, endPoint: .bottom)
                }
        }
        .ignoresSafeArea()
        .accessibilityHidden(true)
    }

    private var header: some View {
        HStack(spacing: 12) {
            Button(action: goHome) {
                Image(systemName: "house")
                    .font(.system(size: 18, weight: .medium))
                    .frame(width: 48, height: 44)
                    .background(.black.opacity(0.20), in: RoundedRectangle(cornerRadius: 10))
                    .contentShape(Rectangle())
            }
            .buttonStyle(.plain).foregroundStyle(sportWhite)
            .accessibilityLabel("返回主页")
            .accessibilityIdentifier("sport-home-button")
            Text("SPORT").italic().tracking(1.5)
                .font(.system(size: 15, weight: .medium))
                .padding(.horizontal, 9).padding(.vertical, 5)
                .background(sportRed)
            Text("PERFORMANCE").italic().tracking(1.3)
                .font(.system(size: 13, weight: .medium))
            Spacer(minLength: 8)
            if !appearance.background.containsCar {
                Button { editingCar.toggle() } label: {
                    Text(editingCar ? "完成" : "调整")
                        .font(.system(size: 13, weight: .medium)).frame(minHeight: 44)
                }
                .buttonStyle(.plain)
                .accessibilityIdentifier("sport-adjust-car")
            }
            Button { showAppearance = true } label: {
                Label("外观", systemImage: "photo.on.rectangle.angled")
                    .font(.system(size: 13, weight: .medium))
                    .frame(minHeight: 44)
            }
            .buttonStyle(.plain)
            .accessibilityIdentifier("sport-appearance-button")
            InstrumentStylePicker(selection: $styleID, accent: sportWhite)
            ConnectionBadge(connection: connection)
            if !connection.isMonitoring {
                Button(connection.isBusy ? "停止" : "连接") {
                    if connection.isBusy { connection.disconnect() } else { connect() }
                }
                .font(.system(size: 13, weight: .medium))
                .frame(minWidth: 44, minHeight: 44)
                .tint(sportWhite)
            }
        }
        .foregroundStyle(sportWhite)
    }

    private func carGesture(in size: CGSize) -> some Gesture {
        MagnificationGesture()
            .updating($pinchScale) { value, state, _ in state = value }
            .onEnded { value in appearance.adjustCar(scale: appearance.presentation.scale * Double(value)) }
            .simultaneously(with: RotationGesture()
                .updating($twist) { value, state, _ in state = value }
                .onEnded { angle in appearance.adjustCar(rotation: appearance.presentation.rotation + angle.degrees) })
            .simultaneously(with: DragGesture(minimumDistance: 6, coordinateSpace: .named("sport-canvas"))
                .updating($dragTranslation) { value, state, _ in state = value.translation }
                .onEnded { value in
                    appearance.adjustCar(positionX: appearance.presentation.positionX + Double(value.translation.width / max(size.width, 1)),
                                         positionY: appearance.presentation.positionY + Double(value.translation.height / max(size.height, 1)))
                })
    }

    private var pitchControl: some View {
        HStack(spacing: 8) {
            Text("俯视").font(.system(size: 11))
            Slider(value: Binding(get: {
                SportOrbit.boundedPitch(turntablePitchDegrees * .pi / 180) * 180 / .pi
            }, set: { turntablePitchDegrees = $0 }), in: 0...30)
                .accessibilityLabel("展台俯视角度")
                .accessibilityValue("\(Int(turntablePitchDegrees.rounded()))度")
                .accessibilityIdentifier("sport-turntable-pitch")
            Text("\(Int(turntablePitchDegrees.rounded()))°")
                .font(.system(size: 11)).monospacedDigit().frame(width: 26)
        }
        .foregroundStyle(.white).tint(.white)
        .frame(minHeight: 36)
    }

    private var editControls: some View {
        VStack(spacing: 2) {
            HStack {
                Text("车模调整").font(.system(size: 12, weight: .semibold))
                Spacer()
                Button("复位") {
                    appearance.resetCarPresentation()
                    turntablePitchDegrees = 10
                }
                Button("完成") { editingCar = false }
            }
            .font(.system(size: 12)).frame(minHeight: 32)
            carAdjustment("水平位置", value: Binding(get: { appearance.presentation.positionX }, set: { appearance.adjustCar(positionX: $0) }),
                          range: SportCarPresentation.positionRange, multiplier: 100, unit: "%")
            carAdjustment("垂直位置", value: Binding(get: { appearance.presentation.positionY }, set: { appearance.adjustCar(positionY: $0) }),
                          range: SportCarPresentation.positionRange, multiplier: 100, unit: "%")
            carAdjustment("大小", value: Binding(get: { appearance.presentation.scale }, set: { appearance.adjustCar(scale: $0) }),
                          range: SportCarPresentation.scaleRange, multiplier: 100, unit: "%")
            if appearance.car == .model3D {
                pitchControl
            } else {
                carAdjustment("旋转", value: Binding(get: { appearance.presentation.rotation }, set: { appearance.adjustCar(rotation: $0) }),
                              range: SportCarPresentation.rotationRange, unit: "°")
            }
            carAdjustment("亮度", value: Binding(get: { appearance.presentation.light }, set: { appearance.adjustCar(light: $0) }),
                          range: SportCarPresentation.lightRange, multiplier: 100, unit: "%")
            Text(appearance.car == .model3D ? "拖动位置 · 双指缩放 · 自动保存" : "拖动位置 · 双指缩放/旋转 · 自动保存")
                .font(.system(size: 9)).foregroundStyle(.white.opacity(0.65)).padding(.top, 4)
        }
        .padding(.horizontal, 12).padding(.vertical, 8)
        .foregroundStyle(.white).tint(.white)
        .background(.black.opacity(0.92), in: RoundedRectangle(cornerRadius: 14))
        .accessibilityIdentifier("sport-car-adjustments")
    }

    private func carAdjustment(_ title: String, value: Binding<Double>, range: ClosedRange<Double>,
                               multiplier: Double = 1, unit: String) -> some View {
        HStack(spacing: 8) {
            Text(title).font(.system(size: 11)).frame(width: 48, alignment: .leading)
            Slider(value: value, in: range).accessibilityLabel("车模" + title)
            Text("\(Int((value.wrappedValue * multiplier).rounded()))\(unit)")
                .font(.system(size: 11)).monospacedDigit().frame(width: 38, alignment: .trailing)
        }
        .frame(minHeight: 34)
    }

    private func readings(rpm: Double?, speed: Double?, size: CGSize) -> some View {
        let rpmColor = (rpm ?? 0) >= 6500 ? sportRed : (rpm ?? 0) >= 5500 ? sportAmber : sportWhite
        return VStack(alignment: .leading, spacing: 12) {
            HStack(alignment: .firstTextBaseline, spacing: 8) {
                Text(rpm.map { Int($0.rounded()).formatted() } ?? "—")
                    .font(.system(size: min(70, size.height * 0.19), weight: .light))
                    .monospacedDigit().tracking(-2)
                    .foregroundStyle(rpmColor)
                    .contentTransition(.numericText())
                    .animation(rpm == nil ? nil : .linear(duration: 0.16), value: rpm)
                    .lineLimit(1).minimumScaleFactor(0.7)
                    .accessibilityIdentifier("sport-rpm")
                Text("RPM").font(.system(size: 12)).foregroundStyle(sportWhite.opacity(0.65))
            }
            HStack(alignment: .firstTextBaseline, spacing: 28) {
                HStack(alignment: .firstTextBaseline, spacing: 7) {
                    Text(speed.map { String(Int($0)) } ?? "—")
                        .font(.system(size: min(42, size.height * 0.115), weight: .light))
                        .monospacedDigit().contentTransition(.numericText())
                        .accessibilityIdentifier("sport-speed")
                    Text("km/h").font(.system(size: 12)).foregroundStyle(sportWhite.opacity(0.65))
                }
                HStack(alignment: .firstTextBaseline, spacing: 6) {
                    // No gear PID is verified for this vehicle. Never infer a
                    // real gear from speed/RPM or show a demo value as live.
                    Text(connection.demoGearText ?? "—")
                        .font(.system(size: min(42, size.height * 0.115), weight: .light))
                        .monospacedDigit()
                    Text("档").font(.system(size: 12)).foregroundStyle(sportWhite.opacity(0.65))
                }
                .accessibilityElement(children: .ignore)
                .accessibilityLabel("档位")
                .accessibilityValue(connection.demoGearDescription)
                .accessibilityIdentifier("sport-gear")
            }
            .foregroundStyle(sportWhite)
        }
        .shadow(color: .black.opacity(0.5), radius: 8, y: 2)
    }
}

private struct SportRPMRibbon: View {
    let rpm: Double?

    var body: some View {
        Canvas { context, size in
            let left: CGFloat = 3
            let span = max(1, size.width - 12)
            let lowThickness = max(17, min(47, size.width * 0.078))
            let highThickness = max(8, min(17, size.width * 0.028))
            let rise = max(5, size.height - lowThickness - 29)
            let gap = max(2, min(4, size.width * 0.006))
            let count = SportRPMScale.segmentCount
            let active = SportRPMScale.litSegments(rpm: rpm)
            func y(_ t: CGFloat) -> CGFloat { 6 + rise * pow(1 - t, 2.6) }
            func thickness(_ t: CGFloat) -> CGFloat {
                highThickness + (lowThickness - highThickness) * pow(1 - t, 1.3)
            }
            for index in 0..<count {
                let x0 = left + CGFloat(index) / CGFloat(count) * span + gap / 2
                let x1 = left + CGFloat(index + 1) / CGFloat(count) * span - gap / 2
                let t0 = (x0 - left) / span, t1 = (x1 - left) / span
                let skew0 = min(span / CGFloat(count) * 0.65, thickness(t0) * 0.28)
                let skew1 = min(span / CGFloat(count) * 0.65, thickness(t1) * 0.28)
                var segment = Path()
                segment.move(to: CGPoint(x: x0 + skew0, y: y(t0)))
                segment.addLine(to: CGPoint(x: x1 + skew1, y: y(t1)))
                segment.addLine(to: CGPoint(x: x1, y: y(t1) + thickness(t1)))
                segment.addLine(to: CGPoint(x: x0, y: y(t0) + thickness(t0)))
                segment.closeSubpath()
                let atRPM = (Double(index) + 0.5) / Double(count) * SportRPMScale.maximum
                let tint = atRPM >= 6500 ? sportRed : atRPM >= 5500 ? sportAmber : sportWhite
                context.fill(segment, with: .color(tint.opacity(index < active ? 1 : 0.16)))
            }
            for mark in 0...7 {
                let t = CGFloat(mark) / 7
                let text = Text(String(mark))
                    .font(.system(size: 13, weight: .regular))
                    .foregroundStyle(mark >= 6 ? sportRed : sportWhite.opacity(0.8))
                context.draw(text, at: CGPoint(x: left + t * span + (mark == 7 ? 0 : 3),
                                              y: y(t) + thickness(t) + 18),
                             anchor: mark == 0 ? .leading : mark == 7 ? .trailing : .center)
            }
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("完整转速量程，零至七千转")
        .accessibilityValue(rpm.map { "当前 \(Int($0)) 转" } ?? "暂无有效转速数据")
        .accessibilityIdentifier("sport-rpm-ribbon")
    }
}
