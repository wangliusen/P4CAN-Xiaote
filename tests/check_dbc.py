"""Synthetic status fixtures, independently checked by the pinned public DBC.

No captured vehicle readings or user settings are included.
"""
from pathlib import Path

STATUS_FRAMES = [
    (0x102, "2100000000000000", {"VCLEFT_frontLatchStatus": 1, "VCLEFT_rearLatchStatus": 2}),
    (0x103, "5200000000000000", {"VCRIGHT_frontLatchStatus": 2, "VCRIGHT_rearLatchStatus": 5}),
    (0x3F5, "0000005005101400", {"VCFRONT_lowBeamLeftStatus": 1, "VCFRONT_lowBeamRightStatus": 1,
                               "VCFRONT_highBeamLeftStatus": 1, "VCFRONT_highBeamRightStatus": 1,
                               "VCFRONT_sideMarkersStatus": 1,
                               "VCFRONT_turnSignalLeftStatus": 1, "VCFRONT_turnSignalRightStatus": 1}),
    (0x273, "00000000c8020000", {"UI_autoHighBeamEnabled": 1, "UI_displayBrightnessLevel": 100}),
    (0x2B6, "0004", {"DI_vehicleHoldTelltaleOn": 1}),
    (0x399, "93000000000c0000", {"DAS_autopilotState": 3, "DAS_autopilotHandsOnState": 3,
                               "DAS_blindSpotRearLeft": 1, "DAS_blindSpotRearRight": 2}),
    (0x3D9, "0000000000401800", {"UI_mppSpeedLimit": 120, "UI_mapSpeedLimitUnits": 1,
                               "UI_conditionalLimitActive": 0}),
]


def check_dbc():
    import cantools
    db = cantools.database.load_file(Path(__file__).resolve().parents[1] / "third_party/model3dbc/model3-status.dbc")
    results = []
    vectors = STATUS_FRAMES + [
        (0x3D9, "0000000000403400", {"UI_gpsNmeaMIA":1,"UI_mapSpeedLimitUnits":1,"UI_mppSpeedLimit":100}),
        (0x238, "802d001000000000", {"UI_mapSpeedLimit":13,"UI_mapSpeedUnits":1,
            "UI_mapSpeedLimitDependency":0,"UI_mapSpeedLimitType":1,"UI_gpsRoadMatch":1}),
        (0x238, "002e001000000000", {"UI_mapSpeedLimit":14,"UI_mapSpeedUnits":0}),
        (0x399, "000c000000000000", {"DAS_fusedSpeedLimit":60}),
        (0x399, "00bf000000000000", {"DAS_fusedSpeedLimit":155}),
        (0x266, "78f8000000000000", {"RearPower266": 60}),
        (0x266, "88ff000000000000", {"RearPower266": -60}),
        (0x266, "00f8000000000000", {"RearPower266": 0}),
        (0x266, "18fc000000000000", {"RearPower266": -500}),
        (0x2E5, "29f8000000000000", {"FrontPower2E5": 20.5}),
        (0x2E5, "d7ff000000000000", {"FrontPower2E5": -20.5}),
        (0x273, "000000004b000000", {"UI_displayBrightnessLevel": 37.5}),
        (0x273, "00000000fe000000", {"UI_displayBrightnessLevel": 127}),
        (0x273, "00000000ff000000", {"UI_displayBrightnessLevel": 127.5}),
        (0x3D9, "0000000000000d00", {"UI_mppSpeedLimit": 65, "UI_mapSpeedLimitUnits": 0}),
        (0x3D9, "000000000040980c", {"UI_mppSpeedLimit": 120, "UI_conditionalSpeedLimit": 60,
                                   "UI_mapSpeedLimitUnits": 1, "UI_conditionalLimitActive": 1}),
    ]
    for identifier, data, expected in vectors:
        actual = db.decode_message(identifier, bytes.fromhex(data), decode_choices=False)
        assert {name: actual[name] for name in expected} == expected
        results.append({"id": hex(identifier), "data": data, "verified_signals": expected})
    return {"passed": len(results), "vectors": results,
            "source": "https://github.com/joshwardell/model3dbc/blob/master/Model3CAN.dbc",
            "source_git_blob": "2e030e798dc32b076794e2f57e36d620e3d4775a"}

if __name__ == "__main__":
    result = check_dbc()
    print(f"{result['passed']} synthetic CAN vectors match the DBC subset")
