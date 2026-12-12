# Miami Street View trên Nintendo DSi

Prototype đã đi từ trình xem một model đến bản chơi thử thế giới mở. Người chơi có thể đi bộ, bơi, lái xe, chạy thuyền và bay qua các khu Miami trong khi ROM tải bản đồ theo vị trí.

## Đã hoàn thành

| Hạng mục | Có trong bản ROM hiện tại |
| --- | --- |
| **Bản đồ Miami** | Đóng gói toàn bộ bản đồ từ dữ liệu gốc thành lưới **30 × 27 ô**, phủ khoảng **1,92 × 1,73 km**. NitroFS tải các ô quanh người chơi, còn LOD giảm chi tiết cảnh xa. |
| **Nhân vật và camera** | Camera góc nhìn thứ ba, model và texture gốc, animation đi bộ, chạy, đấm, bơi và trèo bờ. |
| **Phương tiện** | 30 mẫu ô tô và biến thể, 5 mô tô, 6 phương tiện nước, 2 trực thăng và metro dùng model và texture gốc. NitroFS có **949 marker** giữ tọa độ mặt bằng, hướng xe và danh sách mẫu của từng điểm. **X** để lên xuống xe. Trực thăng dùng **B** để lên và **Y** để xuống. Metro chạy theo hai tuyến gốc đã căn với tọa độ bản đồ. |
| **NPC và truy nã** | 43 mẫu NPC được dùng cho người đi bộ và tài xế. Cướp xe hoặc dùng vũ khí trúng NPC làm tăng truy nã đến **mức 5**. Tối đa **5 xe** truy đuổi và có trực thăng ở mức 5. Cảnh sát có thể xuống xe, ngắm bắn và làm rơi Beretta cùng số đạn còn lại khi bị hạ. **Y** có thể khóa cảnh sát đang đi bộ để đánh trả. |
| **Danh mục và cá sấu** | **SELECT** mở danh mục 97 mẫu, ngoài Johnny. **L/R** đổi mẫu và **Y** đổi nhóm. **X** đưa mẫu vào bản đồ khi gần điểm hoặc vùng spawn phù hợp. Cá sấu xuất hiện trong **6 vùng đầm lầy gốc**, dùng animation gốc để bơi, bò và cắn. |
| **Giao thông theo làn** | Xe dân sự bám làn phải và giảm tốc khi rẽ. Xe đến sau chờ ở ngoài giao lộ cho tới khi xe đi trước qua hết. Cảnh sát chọn đường theo vị trí người chơi, thử đổi tuyến nếu nhánh phía trước bị chặn và lách qua xe chắn cùng làn. Cùng một xe cảnh sát có thể bám đuổi khi đổi ô bản đồ. Mạng làn tạo từ minimap và dữ liệu va chạm gốc nằm trong NitroFS. |
| **Chiến đấu và HUD** | Chạm icon để đổi giữa tay không và **9 vũ khí có thể nhặt**. **Y** khóa và hủy khóa NPC, kể cả khi dùng tay không. Màn hình dưới dùng sprite gốc cho minimap, từng vũ khí, thanh máu, số đạn và huy hiệu truy nã. |
| **Máu và đạn** | Bắt đầu với **100 máu và Beretta 12 viên**. Mỗi vũ khí giữ băng và đạn dự trữ riêng. Lựu đạn và Molotov hiện số món còn lại. Mỗi lần bắn hoặc ném trừ một đơn vị. Ngoài nhiệm vụ, **START** đưa về điểm xuất phát và đặt lại kho vũ khí. |
| **Vật phẩm và nạp đạn** | **44 túi máu và 16 điểm vũ khí** giữ tọa độ gốc. Đi qua khẩu Beretta cảnh sát làm rơi để nhận số đạn còn lại. Đạn cho khẩu đã sở hữu vào túi dự trữ. Chạm bộ đếm đạn để nạp khẩu đang cầm. Túi máu hồi tối đa 50 máu. |
| **Checkpoint và bệnh viện** | Đi bộ tới mũi tên để kích hoạt checkpoint thử lại nhiệm vụ. Khi hết máu, nhân vật hồi sinh ở **bệnh viện Downtown** với 100 máu và truy nã về 0. Kho vũ khí và tiến độ phiên chơi được giữ lại. Minimap đánh dấu bệnh viện bằng biểu tượng tim gốc. |
| **Quick Delivery** | Đi theo cờ hồng gốc trên minimap để nhận nhiệm vụ ở CP 2, lấy hàng ở CP 3 rồi giao ở CP 4. Có 90 giây mỗi chặng. Hết giờ hoặc bấm **START** thử lại từ checkpoint. Hết máu đưa người chơi tới bệnh viện và cho lại thời gian làm chặng hiện tại. Chặng và checkpoint tự lưu vào thẻ FAT ghi được. |

**Kết quả kiểm thử giao thông trên melonDS ở chế độ DSi** ghi nhận **1.560 tam giác gửi vẽ mỗi khung hình** trong 2.287 khung, với 0 lần tràn đa giác và 0 lỗi tải ô. Hai taxi tới cùng giao lộ lần lượt đi qua sau khi một xe nhường. Cùng một xe cảnh sát vượt taxi chắn làn và liên tục bám người chơi khi người chơi qua ba ranh giới ô. Xe cảnh sát đi qua bốn ranh giới theo lộ trình của nó.

Trong lượt thử checkpoint trước đó, nhân vật hồi sinh tại **CP 2** với **100 máu**, **11 viên trong băng và 12 viên dự trữ**. Việc hồi sinh đọc thêm năm khối NitroFS. Vật phẩm đã nhặt vẫn đang chờ xuất hiện lại và chiếc taxi được giữ tại chỗ va chạm.

**Kiểm thử nhiệm vụ trên melonDS ở chế độ DSi** giữ **1.560 tam giác gửi vẽ mỗi khung** trong 2.128 khung qua ba lần chạy. Lượt đầu hết giờ và thử lại từ CP 2. Lượt hai mở bản lưu ở CP 3, cạn máu, thử lại chặng giao hàng và hoàn thành ở CP 4. Lượt ba mở lại ROM và giữ trạng thái đã giao. Nhật ký ghi 0 lỗi tải ô và 0 lần tràn đa giác.

**Kiểm thử spawn trên melonDS ở chế độ DSi** xác nhận nhặt được túi máu và đạn tại tọa độ gốc. Ô tô, mô tô, thuyền và trực thăng xuất hiện đúng marker được lấy mẫu. Cá sấu xuất hiện trong vùng đầm lầy và lượt thử ngoài khơi không có cá sấu. Cảnh giữ **1.560 tam giác gửi vẽ mỗi khung** trong 1.436 khung chơi, có đi qua ranh giới ô, với 0 lỗi tải ô, 0 lỗi đọc model và 0 lần tràn đa giác.

**Kiểm thử kho vũ khí trên melonDS ở chế độ DSi** nhặt, vẽ trên tay và sử dụng đủ **9 loại**. Lượt thử xác nhận đổi qua lại giữa Beretta và AK47 giữ đúng số đạn, nạp được AK47 và RPG, đồng thời khóa và bắn trúng NPC. Cảnh gửi vẽ **1.560 tam giác mỗi khung** trong 764 khung, với 0 lỗi tải ô, 0 lỗi đọc model và 0 lần tràn đa giác.

**Kiểm thử truy nã trên melonDS ở chế độ DSi** ghi nhận mức tăng từ 1 đến 5, giữ ở 5 sau hai phát trúng tiếp theo và sáng đủ năm huy hiệu trên HUD. Xe cảnh sát xuất hiện ở mức 5. Cảnh gửi vẽ **1.560 tam giác mỗi khung** trong 384 khung, với 0 lỗi tải ô và 0 lần tràn đa giác.

**Kiểm thử tăng viện trên melonDS ở chế độ DSi** ghi nhận đủ 1, 2, 3, 4 và 5 xe ở các mức tương ứng. Trực thăng chỉ hoạt động ở mức 5, xuất hiện cùng xe cảnh sát trong khung hình và tiếp tục bám khi người chơi qua ranh giới ô. Hai lượt thử gửi vẽ **1.560 tam giác mỗi khung** trong 1.651 khung, với 0 lỗi tải ô, 0 lỗi đọc model và 0 lần tràn đa giác.

**Kiểm thử cảnh sát đi bộ và bệnh viện trên melonDS ở chế độ DSi** ghi nhận cảnh sát xuống xe, ngắm bắn và gây bốn lần mất máu. Nhân vật hồi sinh ở điểm Downtown với 100 máu, truy nã về 0 và giữ 11 viên trong băng. Lượt thử gửi vẽ **1.560 tam giác mỗi khung** trong 829 khung chơi, với 0 lỗi tải ô, 0 lỗi đọc model và 0 lần tràn đa giác.

**Kiểm thử nhặt súng cảnh sát trên melonDS ở chế độ DSi** hạ một cảnh sát sau khi người đó bắn một phát. Cảnh sát làm rơi đúng một khẩu Beretta kèm 23 viên. Đi tới nhặt cộng 23 viên vào dự trữ. Chạm số đạn nạp 3 viên để băng đầy 12 và còn 20 viên dự trữ. Lượt thử gửi vẽ **1.560 tam giác mỗi khung** trong 571 khung, với 0 lỗi tải ô, 0 lỗi đọc model và 0 lần tràn đa giác.

**Kiểm thử danh mục của build trước** mở và vẽ được 88/88 mẫu từ NitroFS. Lượt chơi thử lái ô tô, mô tô, phương tiện nước và trực thăng, ghi nhận metro chạy và cá sấu cắn gây mất máu. Cảnh giữ **1.560 tam giác gửi vẽ mỗi khung** trong 1.527 khung chơi, gồm 388 khung có xe, NPC và cá sấu cùng được vẽ. Nhật ký ghi 0 lỗi đọc model, 0 lỗi tải ô và 0 lần tràn đa giác.

## Lộ trình đề xuất

| Ưu tiên | Việc tiếp theo | Mốc hoàn thành |
| --- | --- | --- |
| **1. Chốt hiệu năng trên máy thật** | Đo FPS, thời gian khung hình và độ trễ NitroFS khi lái qua nhiều ô, bị truy đuổi và bay qua thành phố. | Có số đo trên DSi thật để chỉnh cache và LOD, với ngân sách cảnh khoảng **1.200–1.600 tam giác mỗi khung hình**. |
| **2. Hoàn thiện vòng chơi cơ bản** | **Đã hoàn thành** nhặt đạn, nạp đạn, túi cứu thương và checkpoint. | Có thể tìm thêm đạn khi cạn đạn và tiếp tục từ checkpoint sau khi cạn máu. |
| **3. Cải thiện giao thông và truy đuổi** | **Đã làm** xe chạy theo làn, nhường và rẽ qua giao lộ, vòng chướng ngại và tiếp tục đuổi khi đổi ô. | Đã thử lượt đuổi qua nhiều ô trên melonDS trong ngân sách vẽ. Đo hiệu năng trên DSi thật ở mục 1. |
| **4. Làm nhiệm vụ mẫu** | **Đã hoàn thành** Quick Delivery với cờ minimap, lưu theo chặng và thử lại từ checkpoint. | Đã chạy từ lúc nhận đến lúc giao, kiểm tra cả hết giờ, hết máu và khôi phục khi mở lại ROM. |
| **5. Đánh giá bản cho DS thường** | Đo giới hạn bộ nhớ và tốc độ tải rồi thử cấu hình cache, texture và mật độ NPC thấp hơn. | Xác định cấu hình nào chạy ổn trên DS thật và phạm vi bản đồ có thể hỗ trợ. |

## Bản build hiện tại

[ROM DSi](Miami-Street-View-Police-Loot-DSi.nds) · [Mã nguồn](Miami-Street-View-Police-Loot-source.zip)
