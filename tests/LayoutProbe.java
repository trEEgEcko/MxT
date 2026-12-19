package com.mxt.manxtt;
import android.graphics.RectF;
public class LayoutProbe {
    public static void main(String[] a) throws Exception {
        MainActivity m = new MainActivity();
        float W = 2400, H = 1080, u = H / 10;
        RectF card = MainActivity.cardRect((int) W, (int) H);
        System.out.printf("card %.0f %.0f %.0f %.0f (w %.2fu h %.2fu)%n", card.left, card.top, card.right, card.bottom, card.width() / u, card.height() / u);
        for (int tab = 0; tab < 4; tab++) {
            m.cardTab = tab;
            System.out.println("-- tab " + tab);
            for (Object o : m.cardItems(card, u)) {
                MainActivity.CardItem it = (MainActivity.CardItem) o;
                System.out.printf("g%d v%d %-14s x %.2f..%.2fu  y %.2f..%.2fu  w %.2fu%n", it.g, it.v, it.text, (it.r.left - card.left) / u, (it.r.right - card.left) / u, (it.r.top - card.top) / u, (it.r.bottom - card.top) / u, it.r.width() / u);
            }
        }
    }
}
