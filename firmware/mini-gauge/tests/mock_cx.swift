import Foundation
import CoreBluetooth

final class Peripheral: NSObject, CBPeripheralManagerDelegate {
    var manager: CBPeripheralManager!
    func start() { manager = CBPeripheralManager(delegate: self, queue: nil) }
    func peripheralManagerDidUpdateState(_ peripheral: CBPeripheralManager) {
        guard peripheral.state == .poweredOn else { print("Bluetooth state: \(peripheral.state.rawValue)"); fflush(stdout); return }
        let service = CBMutableService(type: CBUUID(string: "FFF0"), primary: true)
        let notify = CBMutableCharacteristic(type: CBUUID(string: "FFF1"), properties: [.notify], value: nil, permissions: [.readEncryptionRequired])
        let write = CBMutableCharacteristic(type: CBUUID(string: "FFF2"), properties: [.write], value: nil, permissions: [.writeEncryptionRequired])
        service.characteristics = [notify, write]
        peripheral.add(service)
    }
    func peripheralManager(_ peripheral: CBPeripheralManager, didAdd service: CBService, error: Error?) {
        if let error { print("Service error: \(error)"); fflush(stdout); return }
        peripheral.startAdvertising([CBAdvertisementDataLocalNameKey: "OBDLink CX TEST", CBAdvertisementDataServiceUUIDsKey: [CBUUID(string: "FFF0")]])
    }
    func peripheralManagerDidStartAdvertising(_ peripheral: CBPeripheralManager, error: Error?) {
        print(error.map { "Advertising error: \($0)" } ?? "Mock CX advertising")
        fflush(stdout)
    }
    func peripheralManager(_ peripheral: CBPeripheralManager, didReceiveWrite requests: [CBATTRequest]) {
        for request in requests { peripheral.respond(to: request, withResult: .requestNotSupported) }
    }
}
let peripheral = Peripheral()
peripheral.start()
RunLoop.main.run()
