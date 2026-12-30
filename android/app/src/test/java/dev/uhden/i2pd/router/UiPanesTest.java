/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;

import dev.uhden.i2pd.router.UiPanes.Screen;

import java.util.List;

import org.junit.Test;

/** Pixel coordinates are independent of the host density. */
public final class UiPanesTest {
    private static final UiPanes.Size SIZE = new UiPanes.Size(288, 420, 216, 320, 8);
    private static final UiPanes.Frame SAFE = new UiPanes.Frame(20, 32, 980, 720);
    private static final UiPanes.Fold HINGE = new UiPanes.Fold(true, 450, 480);

    @Test
    public void flatResizeReusesOneDetailAndIncludesRailInThreshold() {
        var narrow = new UiPanes.Frame(0, 0, 787, 320);
        var expanded = new UiPanes.Frame(0, 0, 788, 320);
        assertEquals(new UiPanes(narrow, 0, 0, 0, 0),
                UiPanes.measure(narrow, List.of(), SIZE, 80, false, Screen.TOOL));
        assertEquals(new UiPanes(expanded, 288, 0, 0, 0),
                UiPanes.measure(expanded, List.of(), SIZE, 80, false, Screen.TOOL));
        assertEquals(new UiPanes(expanded, 0, 0, 0, 0),
                UiPanes.measure(expanded, List.of(), SIZE, 80, false, Screen.ROOT));
        assertEquals(new UiPanes(expanded, 0, 0, 0, 0),
                UiPanes.measure(expanded, List.of(), SIZE, 80, false, Screen.MORE));
    }

    @Test
    public void insetsCannotExpandTheWindowDuringResize() {
        var root = new UiPanes.Frame(10, 20, 1000, 800);
        assertEquals(SAFE, root.inset(10, 12, 20, 80));
        assertEquals(new UiPanes.Frame(20, 32, 980, 32), root.inset(10, 12, 20, 900));
        var tiny = new UiPanes.Frame(10, 20, 16, 24);
        assertEquals(new UiPanes.Frame(16, 24, 16, 24), tiny.inset(10, 12, 20, 900));
    }

    @Test
    public void bookFoldLeavesTheRailAndListOnTheLogicalStartSide() {
        // The toolbar uses the detail span, opposite the rail.
        assertEquals(new UiPanes(SAFE, 342, 46, 0, 468),
                UiPanes.measure(SAFE, List.of(HINGE), SIZE, 80, false, Screen.ROOT));
        assertEquals(new UiPanes(SAFE, 412, 46, 0, 538),
                UiPanes.measure(SAFE, List.of(HINGE), SIZE, 80, true, Screen.TOOL));
        assertEquals(new UiPanes(SAFE, 0, 0, 388, 468),
                UiPanes.measure(SAFE, List.of(HINGE), SIZE, 80, false, Screen.MORE));
        assertEquals(new UiPanes(SAFE, 0, 0, 458, 538),
                UiPanes.measure(SAFE, List.of(HINGE), SIZE, 80, true, Screen.MORE));
    }

    @Test
    public void setupAndBottomNavigationDoNotCrossAHinge() {
        assertEquals(new UiPanes(new UiPanes.Frame(488, 32, 980, 720), 0, 0, 0, 0),
                UiPanes.measure(SAFE, List.of(HINGE), SIZE, 0, false, Screen.ROOT));
        assertEquals(new UiPanes(new UiPanes.Frame(488, 32, 980, 720), 0, 0, 0, 0),
                UiPanes.measure(SAFE, List.of(HINGE), SIZE, 80, false, Screen.SETUP));
        var edge = new UiPanes.Fold(true, 30, 65);
        assertEquals(new UiPanes(new UiPanes.Frame(73, 32, 980, 720), 0, 0, 0, 0),
                UiPanes.measure(SAFE, List.of(edge), SIZE, 80, false, Screen.ROOT));
    }

    @Test
    public void narrowFoldCanHoldJustTheRail() {
        var crease = new UiPanes.Fold(true, 240, 240);
        assertEquals(new UiPanes(SAFE, 0, 0, 148, 228),
                UiPanes.measure(SAFE, List.of(crease), SIZE, 80, false, Screen.TOOL));
    }

    @Test
    public void foldedThresholdsIncludeBothSidesOfTheCrease() {
        var book = new UiPanes.Frame(0, 0, 632, 500);
        var crease = new UiPanes.Fold(true, 304, 304);
        var mirrored = new UiPanes.Fold(true, 328, 328);
        var split = new UiPanes(book, 216, 16, 0, 312);
        assertEquals(split, UiPanes.measure(book, List.of(crease), SIZE, 80, false, Screen.TOOL));
        assertEquals(split, UiPanes.measure(book, List.of(mirrored), SIZE, 80, true, Screen.TOOL));

        var narrowStart = new UiPanes.Fold(true, 303, 303);
        assertEquals(new UiPanes(book, 0, 0, 231, 311),
                UiPanes.measure(book, List.of(narrowStart), SIZE, 80, false, Screen.TOOL));
        var narrowEnd = new UiPanes.Frame(0, 0, 631, 500);
        assertEquals(new UiPanes(new UiPanes.Frame(312, 0, 631, 500), 0, 0, 0, 0),
                UiPanes.measure(narrowEnd, List.of(crease), SIZE, 80, false, Screen.TOOL));
    }

    @Test
    public void tabletopChoosesUnbrokenHeightAfterKeyboardAndCutout() {
        var table = new UiPanes.Fold(false, 310, 330);
        assertEquals(new UiPanes.Frame(20, 338, 980, 720),
                UiPanes.measure(SAFE, List.of(table), SIZE, 80, false, Screen.ROOT).frame());
        var typing = new UiPanes.Frame(20, 32, 980, 445);
        assertEquals(new UiPanes.Frame(20, 32, 980, 302),
                UiPanes.measure(typing, List.of(table), SIZE, 80, false, Screen.ROOT).frame());
        var small = new UiPanes.Frame(20, 32, 980, 290);
        assertEquals(small,
                UiPanes.measure(small, List.of(table), SIZE, 80, false, Screen.ROOT).frame());
    }

    @Test
    public void transientOcclusionNeverRestoresPixelsUnderTheHinge() {
        var table = new UiPanes.Fold(false, 310, 330);
        var hidden = new UiPanes.Frame(20, 312, 980, 328);
        var sliver = new UiPanes.Frame(20, 308, 980, 334);
        assertEquals(new UiPanes.Frame(20, 312, 980, 312),
                UiPanes.measure(hidden, List.of(table), SIZE, 0, false, Screen.ROOT).frame());
        assertEquals(new UiPanes.Frame(20, 330, 980, 334),
                UiPanes.measure(sliver, List.of(table), SIZE, 0, false, Screen.ROOT).frame());
        var book = new UiPanes.Frame(452, 0, 472, 500);
        assertEquals(new UiPanes(new UiPanes.Frame(452, 0, 452, 500), 0, 0, 0, 0),
                UiPanes.measure(book, List.of(HINGE), SIZE, 80, true, Screen.TOOL));
    }

    @Test
    public void multipleUnorderedFeaturesNeverBridgeAnIntermediateHinge() {
        var second = new UiPanes.Fold(true, 900, 920);
        var table = new UiPanes.Fold(false, 310, 330);
        assertEquals(new UiPanes(new UiPanes.Frame(20, 338, 892, 720), 342, 46, 0, 468),
                UiPanes.measure(SAFE, List.of(second, table, HINGE, HINGE), SIZE, 80,
                        false, Screen.ROOT));
    }
}
