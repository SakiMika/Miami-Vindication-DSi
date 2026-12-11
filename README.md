# Miami Street View trên Nintendo DSi

Prototype đã đi từ trình xem một model đến bản chơi thử thế giới mở. Người chơi có thể đi bộ, bơi, lái xe, chạy thuyền và bay qua các khu Miami trong khi ROM tải bản đồ theo vị trí.

## Đã hoàn thành

| Hạng mục | Có trong bản ROM hiện tại |
| --- | --- |
| **Bản đồ Miami** | Đóng gói toàn bộ bản đồ từ dữ liệu gốc thành lưới **30 × 27 ô**, phủ khoảng **1,92 × 1,73 km**. NitroFS tải các ô quanh người chơi, còn LOD giảm chi tiết cảnh xa. |
| **Nhân vật và camera** | Camera góc nhìn thứ ba, model và texture gốc, animation đi bộ, chạy, đấm, bơi và trèo bờ. |
| **Phương tiện** | Taxi, xe máy, ca nô và trực thăng dùng model và texture gốc. **X** để lên xuống. Khi lái trực thăng, **B** nâng độ cao và **Y** hạ độ cao. |
| **NPC và truy nã** | Có người đi bộ, taxi có tài xế và một xe cảnh sát truy đuổi. Cướp taxi hoặc bắn trúng NPC làm tăng truy nã từ **1 đến 3 mức**. |
| **Chiến đấu và HUD** | Chạm biểu tượng để đổi tay không hoặc súng lục. **Y** khóa và hủy khóa NPC ở cả hai chế độ. Màn hình dưới dùng asset gốc cho minimap, biểu tượng vũ khí, thanh máu, số đạn và huy hiệu truy nã. |
| **Máu và đạn** | Bắt đầu với **100 máu và 12 viên**. Mỗi phát trừ một viên kể cả khi hụt. Va chạm mạnh khi lái taxi hoặc xe máy làm mất máu. **START** đưa về điểm xuất phát và hồi đầy máu lẫn đạn. |

**Kết quả kiểm thử trên melonDS ở chế độ DSi** ghi nhận **1.560 tam giác gửi vẽ mỗi khung hình** trong lượt thử mới nhất và không tràn bộ nhớ đa giác. Bài thử đã đi qua hai ranh giới ô bản đồ, bắn cạn đạn và xác nhận một cú đâm taxi làm máu giảm từ **100 xuống 73**.

## Lộ trình đề xuất

| Ưu tiên | Việc tiếp theo | Mốc hoàn thành |
| --- | --- | --- |
| **1. Chốt hiệu năng trên máy thật** | Đo FPS, thời gian khung hình và độ trễ NitroFS khi lái qua nhiều ô, bị truy đuổi và bay qua thành phố. | Có số đo trên DSi thật để chỉnh cache và LOD, với ngân sách cảnh khoảng **1.200–1.600 tam giác mỗi khung hình**. |
| **2. Hoàn thiện vòng chơi cơ bản** | Thêm nhặt đạn, nạp đạn, túi cứu thương và checkpoint. | Người chơi có thể tiếp tục từ checkpoint sau khi hết đạn hoặc cạn máu. |
| **3. Cải thiện giao thông và truy đuổi** | Cho xe đi theo làn và qua giao lộ. Cải thiện cách cảnh sát vòng qua chướng ngại, tìm lại người chơi và tiếp tục đuổi khi đổi ô. | Một cuộc truy đuổi qua nhiều khu vẫn hoạt động ổn định và giữ trong ngân sách vẽ. |
| **4. Làm nhiệm vụ mẫu** | Dùng minimap để chỉ điểm đến, thêm điều kiện hoàn thành và lưu tiến độ. | Có một nhiệm vụ ngắn chơi được từ lúc nhận đến lúc hoàn thành và có thể thử lại từ checkpoint. |
| **5. Đánh giá bản cho DS thường** | Đo giới hạn bộ nhớ và tốc độ tải rồi thử cấu hình cache, texture và mật độ NPC thấp hơn. | Xác định cấu hình nào chạy ổn trên DS thật và phạm vi bản đồ có thể hỗ trợ. |

## Bản build hiện tại

[ROM DSi](Miami-Street-View-Vitals-HUD-DSi.nds) · [Mã nguồn](Miami-Street-View-Vitals-HUD-source.zip)
