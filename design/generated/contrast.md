<!-- このファイルは design/generate_tokens.py が design/tokens.json から作ります。直接編集しないでください -->
# コントラスト比

| テーマ | 文字 | 背景 | 比 | 基準 | 結果 | メモ |
| --- | --- | --- | --- | --- | --- | --- |
| light | text `#1E2630` | background `#EEF2F6` | 13.57:1 | 4.5:1 | OK |  |
| light | text `#1E2630` | surface `#F8FAFC` | 14.60:1 | 4.5:1 | OK |  |
| light | textMuted `#5A6573` | background `#EEF2F6` | 5.27:1 | 4.5:1 | OK |  |
| light | textMuted `#5A6573` | surface `#F8FAFC` | 5.66:1 | 4.5:1 | OK |  |
| light | onAccent `#F8FAFC` | accent `#B45309` | 4.80:1 | 4.5:1 | OK | アクセントの塗りの上の文字 |
| light | text `#1E2630` | control `#E3E8EE` | 12.39:1 | 4.5:1 | OK | ボタンの文字 |
| light | accent `#B45309` | background `#EEF2F6` | 4.46:1 | 3.0:1 | OK | 大きな文字と塗りにだけ使う |
| light | accent `#B45309` | surface `#F8FAFC` | 4.80:1 | 3.0:1 | OK | 大きな文字と塗りにだけ使う |
| dark | text `#E2E4E7` | background `#121315` | 14.59:1 | 4.5:1 | OK |  |
| dark | text `#E2E4E7` | surface `#1B1C1F` | 13.38:1 | 4.5:1 | OK |  |
| dark | textMuted `#9A9FA6` | background `#121315` | 6.98:1 | 4.5:1 | OK |  |
| dark | textMuted `#9A9FA6` | surface `#1B1C1F` | 6.40:1 | 4.5:1 | OK |  |
| dark | onAccent `#121315` | accent `#F0A43A` | 8.92:1 | 4.5:1 | OK | アクセントの塗りの上の文字 |
| dark | text `#E2E4E7` | control `#26282C` | 11.59:1 | 4.5:1 | OK | ボタンの文字 |
| dark | accent `#F0A43A` | background `#121315` | 8.92:1 | 3.0:1 | OK | 大きな文字と塗りにだけ使う |
| dark | accent `#F0A43A` | surface `#1B1C1F` | 8.18:1 | 3.0:1 | OK | 大きな文字と塗りにだけ使う |
| oled | text `#A3A3A3` | background `#000000` | 8.33:1 | 4.5:1 | OK |  |
| oled | text `#A3A3A3` | surface `#080808` | 7.94:1 | 4.5:1 | OK |  |
| oled | textMuted `#7A7A7A` | background `#000000` | 4.89:1 | 4.5:1 | OK |  |
| oled | textMuted `#7A7A7A` | surface `#080808` | 4.67:1 | 4.5:1 | OK |  |
| oled | onAccent `#000000` | accent `#808080` | 5.32:1 | 4.5:1 | OK | アクセントの塗りの上の文字 |
| oled | text `#A3A3A3` | control `#141414` | 7.30:1 | 4.5:1 | OK | ボタンの文字 |
| oled | accent `#808080` | background `#000000` | 5.32:1 | 3.0:1 | OK | 大きな文字と塗りにだけ使う |
| oled | accent `#808080` | surface `#080808` | 5.07:1 | 3.0:1 | OK | 大きな文字と塗りにだけ使う |

基準: 普通の文字は 4.5:1、大きな文字と塗りは 3:1 (WCAG 2.1 AA)。
