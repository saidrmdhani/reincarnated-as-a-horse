# Falaj at the Date Grove

Choose **Ride Alone** or join a Pine Valley server. Follow the pale trail past the cabins to the palms at the far end. The stone channels and wheel are on the open side of the grove. Walk up to the sluice and press **U** to send water to the wheel. Press **U** again to return water to the palms. The date tray still uses **T**.

The server checks that the rider is grounded and in reach. It replicates the selected outlet and the wheel's motion timing, so another rider arriving mid-flow can see the active branch and wheel. Switching away from the wheel holds its last angle.

[UNESCO's Aflaj Irrigation Systems of Oman](https://whc.unesco.org/en/list/1207/) describes gravity-fed channels and sluices used to allocate water. The grove and stone works are an original diorama inspired by those features. The adjoining wheel is a gameplay demonstration.

## Check with two riders

```sh
Tools/check Falaj
MAP=/Game/Features/PineValley/PineTrail ./Tools/test-server.sh Falaj FalajProbe
```

The probe starts at the ordinary Pine Valley spawn. It sends one distant gate request, rides both horses to the Date Grove clearing, sends the first rider to the gate and the second to the wheel, then checks the shared outlet change in both directions. Rendered clients also verify that the wheel turns and then holds its angle.

For a rendered review, pass an existing absolute folder as `-FalajCapture=<folder>` to save stills. Pass a separate existing `-FalajFilm=<folder>` for each client to record PNG frames at 15 frames per second. Measure performance in a separate run without capture enabled.
