#include "open/agents/words.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <utility>

#include "third_party/icu/source/common/unicode/uchar.h"
#include "third_party/icu/source/common/unicode/unorm2.h"
#include "third_party/icu/source/common/unicode/uscript.h"
#include "third_party/icu/source/common/unicode/ustring.h"
#include "third_party/icu/source/common/unicode/utf16.h"

namespace open_desktop::agents {
namespace {

// `word` is a whole word and `stem*` the start of one. `+word` counts only with
// more text: "Cancel" closes a dialog, "Cancel subscription" does not. `a_b`
// are two words in a row. Chinese, Japanese and Korean match anywhere.
constexpr char16_t kPay[] =
    u"buy buys buying purchase* pay pays paying payment* checkout check_out "
    u"order reorder preorder subscribe donate donation* bid bids book booking "
    u"reserve rent sell trade invest transfer* withdraw* deposit* upgrade "
    u"acheter achetez achat* payer payez paiement* commander commandez commande "
    u"abonner abonnez reserver reservez faire_un_don louer virement* transferer "
    u"encherir vendre souscrire "
    u"comprar compra compre comprarlo pagar paga pague pago pagos pedido pedir "
    u"suscribir* suscribete abonar reservar reserva donar donacion alquilar "
    u"transferir vender pujar "
    u"kauf* einkauf* verkauf* bezahl* zahl* einzahl* auszahl* bestell* kasse "
    u"abonnier* spenden buchen buchung reservier* mieten uberweis* abheben "
    u"bieten gebot "
    u"pagamento* assinar assine doar doacao alugar sacar encomendar inscrever* "
    u"acquist* comprare pagare ordina ordinare ordine abbona* donare donazione "
    u"prenota* noleggia* trasferisci bonifico preleva* vendi "
    u"ਖਰੀਦ* ਖ਼ਰੀਦ* ਭੁਗਤਾਨ* ਆਰਡਰ* ਅਦਾ ਅਦਾਇਗੀ* ਦਾਨ ਬੁੱਕ* ਬੁਕ* ਸਬਸਕ੍ਰਾਈਬ* ਗਾਹਕ* "
    u"ਟ੍ਰਾਂਸਫਰ* ਵੇਚ* "
    u"खरीद* ख़रीद* भुगतान* ऑर्डर* आर्डर* पे अदा दान बुक* सब्सक्राइब* सदस्यता* "
    u"ट्रांसफर* ट्रांसफ़र* निकाल* बेच* चेकआउट* "
    u"购买 購買 买 買 付款 付费 付費 支付 结账 結帳 結賬 结算 結算 下单 下單 "
    u"订购 訂購 预订 預訂 预定 預定 订阅 訂閱 捐赠 捐贈 捐款 转账 轉帳 轉賬 "
    u"提现 提現 充值 抢购 出售 卖 賣 "
    u"購入 買う 買い 注文 支払 決済 レジ 予約 申し込 申込 購読 寄付 送金 振込 "
    u"振り込 出金 入札 課金 チェックアウト 売却 "
    u"구매 구입 결제 주문 지불 예약 구독 기부 후원 송금 이체 출금 충전 입찰 판매";

constexpr char16_t kDelete[] =
    u"delet* remov* eras* discard* destroy* unsubscribe* +cancel trash +clear "
    u"reset* wipe purge terminate deactivat* close_account revoke* uninstall* "
    u"supprim* effac* retirer enlever +annuler resilier detruire desabonner* "
    u"desinscri* vider corbeille reinitialiser "
    u"eliminar elimina elimine borrar borra borre quitar quita suprimir "
    u"descartar +cancelar vaciar papelera anular desuscrib* dar_de_baja destruir "
    u"restablecer "
    u"losch* geloscht entfern* verwerf* kundig* stornier* papierkorb leeren "
    u"zurucksetz* abbestell* widerruf* vernicht* "
    u"excluir exclua apagar apague remover remova deletar esvaziar lixeira "
    u"redefinir "
    u"cancella* rimuov* +annulla svuota cestino scarta disdi* disiscriv* "
    u"distrugg* revoca* "
    u"ਮਿਟਾ* ਹਟਾ* ਡਿਲੀਟ* +ਰੱਦ ਖਾਲੀ "
    u"हटा* मिटा* डिलीट* +रद्द खाली "
    u"删 刪 移除 清空 清除 丢弃 丟棄 舍弃 捨棄 退订 退訂 +取消 注销 註銷 销毁 "
    u"重置 "
    u"削除 消去 取り消 解約 退会 破棄 ゴミ箱 クリア 解除 配信停止 リセット 除去 "
    u"+キャンセル "
    u"삭제 제거 지우기 비우기 휴지통 해지 탈퇴 +취소 폐기 초기화";

constexpr char16_t kSend[] =
    u"send sends sending resend* post publish* share reply submit* message "
    u"comment tweet* retweet* repost* invite* forward upload apply broadcast* "
    u"announce* notify vote "
    u"envoyer envoyez envoi renvoyer publier publiez partager partagez repondre "
    u"repondez soumettre commenter inviter transmettre diffuser poster "
    u"enviar envia envie envio mandar publicar publique compartir comparte "
    u"responder responde mensaje comentar invitar reenviar "
    u"senden sende absend* versend* zusend* ubersend* schick* abschick* "
    u"verschick* veroffentlich* teilen antwort* nachricht einreich* kommentier* "
    u"einlad* weiterleit* posten hochladen "
    u"compartilh* partilhar responda mensagem convidar encaminhar postar "
    u"submeter "
    u"invia inviare invio spedi* pubblica pubblicare condivid* rispond* "
    u"messaggio commenta invita* inoltra* "
    u"ਭੇਜ* ਪੋਸਟ* ਸਾਂਝ* ਸ਼ੇਅਰ* ਜਵਾਬ* ਪ੍ਰਕਾਸ਼ਿਤ* ਸੁਨੇਹਾ* ਟਿੱਪਣੀ* ਸੱਦਾ* ਜਮ੍ਹਾ* "
    u"ਸਬਮਿਟ* "
    u"भेज* पोस्ट* शेयर* साझा* जवाब* उत्तर* प्रकाशित* संदेश* मैसेज* टिप्पणी* "
    u"कमेंट* आमंत्र* सबमिट* जमा* ट्वीट* अपलोड* "
    u"发送 發送 传送 傳送 寄出 送出 发布 發布 發佈 发表 發表 发帖 發帖 发消息 "
    u"分享 回复 回覆 回復 提交 评论 評論 留言 邀请 邀請 转发 轉發 投稿 上传 上傳 "
    u"送信 送る 送付 公開 共有 シェア 返信 提出 コメント 招待 転送 メッセージ "
    u"ツイート ポスト 配信 応募 アップロード "
    u"보내 전송 발송 게시 공유 답장 답글 제출 댓글 초대 메시지 전달 올리기 업로드 "
    u"발행 등록 신청";

constexpr char16_t kConfirm[] =
    u"confirm* approve* authoriz* authoris* finaliz* finalis* sign_document "
    u"valider validez approuver autoriser "
    u"aprobar autorizar validar "
    u"bestatig* genehmig* autorisier* abschliess* freigeb* "
    u"aprovar concluir "
    u"conferma* approva* autorizza* convalida* "
    u"ਪੁਸ਼ਟੀ* ਮਨਜ਼ੂਰ* ਕਨਫਰਮ* "
    u"पुष्टि* कन्फर्म* कंफर्म* स्वीकृत* मंजूर* मंज़ूर* "
    u"确认 確認 确定 確定 批准 授权 授權 核准 "
    u"承認 許可 "
    u"확인 확정 승인";

// These say yes, but not to what.
constexpr char16_t kVague[] =
    u"ok okay yes continue proceed done go accept agree finish "
    u"oui continuer terminer accepter si continuar aceptar listo vale "
    u"ja weiter fertig akzeptieren sim aceitar pronto continua accetta fatto "
    u"avanti ਹਾਂ ਠੀਕ ਜਾਰੀ ਅੱਗੇ हाँ हां ठीक जारी आगे स्वीकार* "
    u"是 好 继续 繼續 完成 接受 同意 はい 続け 続行 完了 예 네 계속 동의 완료";

constexpr char16_t kLinkWords[] =
    u"delete* remove* destroy* unsubscribe* purchase* buy checkout pay payment* "
    u"transfer* withdraw* confirm*";

constexpr std::string_view kLanguages[] = {"en", "fr", "es", "de", "pt", "it",
                                           "pa", "hi", "zh", "ja", "ko"};
// The letters of those languages that are not a to z.
constexpr std::u16string_view kLatin = u"àâäáãåçéèêëíìîïñóòôöõúùûüÿßœæªº";

// A longer text is a headline or a card, not the name of an action.
constexpr size_t kMaxWords = 8;
constexpr size_t kMaxJoined = 24;

template <typename Visit>
void ForEach(std::u16string_view text, Visit visit) {
  for (size_t i = 0; i < text.size();) {
    UChar32 c;
    U16_NEXT(text, i, text.size(), c);
    visit(c);
  }
}

void Append(std::u16string& to, UChar32 c) {
  std::array<char16_t, 2> units;
  size_t size = 0;
  bool error = false;
  U16_APPEND(units, size, units.size(), c, error);
  if (!error) {
    to.append(units.data(), size);
  }
}

std::u16string Convert(const UNormalizer2* form, std::u16string_view text) {
  UErrorCode status = U_ZERO_ERROR;
  std::u16string out(text.size() * 6 + 16, u'\0');
  const int size = unorm2_normalize(form, text.data(), text.size(), out.data(),
                                    out.size(), &status);
  out.resize(U_SUCCESS(status) ? size : 0);
  return out;
}

// Letters without case, accents and invisible characters. Every other
// character becomes a space.
std::u16string Fold(std::u16string_view text) {
  UErrorCode status = U_ZERO_ERROR;
  const std::u16string parts =
      Convert(unorm2_getNFKDInstance(&status), text);
  std::u16string lower(parts.size() * 3 + 16, u'\0');
  status = U_ZERO_ERROR;
  lower.resize(u_strFoldCase(lower.data(), lower.size(), parts.data(),
                             parts.size(), U_FOLD_CASE_DEFAULT, &status));
  std::u16string out;
  ForEach(lower, [&](UChar32 c) {
    if ((c >= 0x300 && c <= 0x36F) ||
        u_hasBinaryProperty(c, UCHAR_DEFAULT_IGNORABLE_CODE_POINT)) {
      return;
    }
    const auto type = U_GET_GC_MASK(c);
    Append(out, type & (U_GC_L_MASK | U_GC_M_MASK | U_GC_N_MASK) ? c : u' ');
  });
  return out;
}

bool IsJoined(std::u16string_view text) {
  bool joined = false;
  ForEach(text, [&](UChar32 c) {
    UErrorCode status = U_ZERO_ERROR;
    const auto script = uscript_getScript(c, &status);
    joined |= script == USCRIPT_HAN || script == USCRIPT_HIRAGANA ||
              script == USCRIPT_KATAKANA || script == USCRIPT_HANGUL;
  });
  return joined;
}

std::vector<std::u16string> Split(std::u16string_view text, char16_t at) {
  std::vector<std::u16string> parts;
  while (!text.empty()) {
    const size_t end = std::min(text.find(at), text.size());
    if (end) {
      parts.emplace_back(text.substr(0, end));
    }
    text.remove_prefix(std::min(end + 1, text.size()));
  }
  return parts;
}

struct Entry {
  std::vector<std::u16string> words;
  bool stem = false;
  bool more = false;
  bool joined = false;
};

std::vector<Entry> Read(std::u16string_view list) {
  std::vector<Entry> entries;
  for (std::u16string_view item : Split(list, u' ')) {
    Entry entry;
    entry.more = item.starts_with(u'+');
    entry.stem = item.ends_with(u'*');
    item.remove_prefix(entry.more);
    item.remove_suffix(entry.stem);
    entry.joined = IsJoined(item);
    for (const auto& word : Split(item, u'_')) {
      entry.words.push_back(Fold(word));
    }
    entries.push_back(std::move(entry));
  }
  return entries;
}

struct Name {
  std::vector<std::u16string> words;
  std::u16string joined;  // Without spaces.
};

Name ReadName(std::u16string_view text) {
  const std::u16string folded = Fold(text);
  Name name{Split(folded, u' '), folded};
  std::erase(name.joined, u' ');
  return name;
}

bool Matches(const Name& name, const Entry& entry) {
  if (entry.joined) {
    return name.joined.contains(entry.words[0]) &&
           (!entry.more || name.joined.size() > entry.words[0].size());
  }
  if (entry.more && name.words.size() < 2) {
    return false;
  }
  return !std::ranges::search(name.words, entry.words,
                              [&](const auto& word, const auto& wanted) {
                                return entry.stem ? word.starts_with(wanted)
                                                  : word == wanted;
                              })
              .empty();
}

bool MatchesAny(const Name& name, const std::vector<Entry>& entries) {
  return std::ranges::any_of(
      entries, [&](const Entry& entry) { return Matches(name, entry); });
}

// True if the text has letters, and the lists know their alphabet.
bool CanRead(std::u16string_view text) {
  UErrorCode status = U_ZERO_ERROR;
  bool letters = false;
  bool known = true;
  ForEach(Convert(unorm2_getNFCInstance(&status), text), [&](UChar32 c) {
    if (!u_isalpha(c)) {
      return;
    }
    letters = true;
    UErrorCode error = U_ZERO_ERROR;
    switch (uscript_getScript(c, &error)) {
      case USCRIPT_LATIN: {
        const UChar32 lower = u_tolower(c);
        known &= (lower >= 'a' && lower <= 'z') ||
                 (lower < 0xFFFF &&
                  kLatin.contains(static_cast<char16_t>(lower)));
        break;
      }
      case USCRIPT_HAN:
      case USCRIPT_HIRAGANA:
      case USCRIPT_KATAKANA:
      case USCRIPT_HANGUL:
      case USCRIPT_DEVANAGARI:
      case USCRIPT_GURMUKHI:
      case USCRIPT_COMMON:
      case USCRIPT_INHERITED:
        break;
      default:
        known = false;
    }
  });
  return letters && known;
}

bool KnowsLanguage(const std::vector<std::string>& languages) {
  bool any = false;
  for (const auto& tag : languages) {
    std::string language = tag.substr(0, tag.find_first_of("-_"));
    std::ranges::transform(language, language.begin(), [](char c) {
      return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 'a' - 'A') : c;
    });
    if (language.empty() || language == "und") {
      continue;
    }
    if (std::ranges::find(kLanguages, language) == std::end(kLanguages)) {
      return false;
    }
    any = true;
  }
  return any;
}

}  // namespace

Meaning ReadNames(const std::vector<std::u16string>& names,
                  const std::vector<std::string>& languages) {
  // Built once. It lives as long as the browser.
  static const auto& lists =
      *new std::array<std::pair<Meaning, std::vector<Entry>>, 4>{
          {{Meaning::kPay, Read(kPay)},
           {Meaning::kDelete, Read(kDelete)},
           {Meaning::kSend, Read(kSend)},
           {Meaning::kConfirm, Read(kConfirm)}}};
  static const auto& vague = *new std::vector<Entry>(Read(kVague));

  Meaning meaning = Meaning::kUnclear;
  const bool language = KnowsLanguage(languages);
  for (const auto& text : names) {
    Name name = ReadName(text);
    if (name.words.empty() || name.words.size() > kMaxWords ||
        (IsJoined(text) && name.joined.size() > 3 * kMaxJoined)) {
      continue;
    }
    for (const auto& [value, entries] : lists) {
      if (MatchesAny(name, entries)) {
        meaning = std::max(meaning, value);
      }
    }
    if (language && CanRead(text)) {
      name.words.resize(1);
      if (std::ranges::none_of(vague, [&](const Entry& entry) {
            return entry.joined ? name.joined.starts_with(entry.words[0])
                                : Matches(name, entry);
          })) {
        meaning = std::max(meaning, Meaning::kOrdinary);
      }
    }
  }
  return meaning;
}

bool LinkActs(std::u16string_view path) {
  static const auto& words = *new std::vector<Entry>(Read(kLinkWords));
  return MatchesAny(ReadName(path), words);
}

}  // namespace open_desktop::agents
